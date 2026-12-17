/*
 * Radiómetro UV/IR - enlace Wi-Fi con ESP32-C5
 *
 * Recibe de la Nucleo-F411RE (USART6, PC6 -> IO4, 115200 8N1) una línea cada 500 ms:
 *   D,t_ms,A0_mV,V_UV_V,nivel,obt_grados,aguja_grados,TAMB_C,TOBJ_C,q_neta_Wm2,buzzer,discrepancia
 * (TOBJ ya calibrada; TAMB/TOBJ = -999 si el MLX no responde).
 *
 * Hace tres cosas:
 *  1. Valida cada línea (12 campos, números válidos y en rango); las malas se descartan y se cuentan.
 *  2. ThingSpeak: cada 20 s envía el PROMEDIO de la ventana (IUV, A0, TOBJ, TAMB, q, obturador),
 *     el nivel MÁXIMO, la alarma (1 si hubo Extremo o buzzer en la ventana) y en "status" el IUV máximo.
 *     Si aparece una alarma, la ventana se cierra antes y se envía en cuanto ThingSpeak lo permite (15 s).
 *     Sin Wi-Fi, las ventanas se guardan en una cola (hasta 180 = 1 hora) y se suben juntas con
 *     bulk_update y su hora real (NTP) cuando vuelve la conexión.
 *  3. Página web en vivo (misma red): http://radiometro.local o la IP que sale por el monitor serie;
 *     se actualiza cada 0,5 s.
 *  4. Control desde la página (ESP32 -> Nucleo por IO5 -> PC7): silenciar el buzzer, apertura del
 *     obturador (0-100 %), modo protección (como "OK alarma" del VI: mientras IUV >= 3 cierra 5 % por
 *     lectura) y buzzer automático. Solo se mandan los comandos "s", "p" y "a" (la Nucleo rechaza los demás).
 *
 * Arduino IDE: placa "ESP32C5 Dev Module", USB CDC On Boot = Enabled (monitor serie a 115200).
 * Pines del ESP32-C5: IO4 = RX (desde PC6 de la Nucleo), IO5 = TX (hacia PC7, opcional). GND común.
 * Los datos privados (Wi-Fi y Write API Key) van en secretos.h.
 */
#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <time.h>
#include <math.h>
#include "secretos.h"

// ---------------- Configuración ----------------
#define PIN_RX          4
#define PIN_TX          5
#define BAUD_NUCLEO     115200
#define PERIODO_TS_MS   20000UL   // ventana normal de promedio
#define MIN_TS_MS       15500UL   // ThingSpeak gratis: mínimo 15 s entre escrituras
#define SIN_DATOS_MS    3000UL    // sin líneas válidas por más de esto -> "sin datos"
#define COLA_MAX        180       // ventanas guardadas sin Wi-Fi (180 x 20 s = 1 h)
#define LOTE_MAX        60        // entradas por cada bulk_update

// Obturador: igual que el VI (100 % -> 40° libre, 0 % -> OBT_CERRADO)
#define OBT_LIBRE       40.0f
#define OBT_CERRADO     89.0f
static int   ap_usuario = 100;        // apertura elegida en la página (%)
static int   ap_prot = 100;           // apertura durante el modo protección (%)
static bool  prot = false;
static uint32_t cmds_enviados = 0;

// Calibración UV (igual que el firmware): IUV = ((A0 - cero) / A)^(1/B)
const float UV_CERO = 160.0f, UV_A = 484.5f, UV_B = 0.417f;

static const char *NIVELES[4] = { "Bajo", "Moderado", "Alto", "Extremo" };

// ---------------- Datos recibidos ----------------
struct Lectura {
  uint32_t t_nucleo;
  float a0, vuv, obt, aguja, tamb, tobj, q, iuv;
  int nivel, buzzer, disc;
  bool ir_ok;
};
static Lectura ult;
static bool hay_ult = false;
static uint32_t t_ult_ms = 0;
static uint32_t lineas_ok = 0, lineas_malas = 0;

// ---------------- Historial para las gráficas de la página ----------------
// Un punto cada 2 s, 300 puntos = últimos 10 min. Se manda en /historia.
#define HIST_N      300
#define HIST_MS     2000
struct PuntoHist { uint32_t t_s; float iuv, tobj, tamb; };
static PuntoHist hist[HIST_N];
static int hist_ini = 0, hist_cnt = 0;
static uint32_t t_hist = 0;

// ---------------- Ventana de promedio ----------------
struct Acum {
  int n, n_ir, nivel_max;
  double iuv, a0, obt, tamb, tobj, q;
  float iuv_max;
  bool alarma;
};
static Acum acc;
static uint32_t t_ventana = 0;

// ---------------- Cola de envíos ----------------
struct Envio {
  uint32_t t_ms;          // millis() al cerrar la ventana (para reconstruir la hora con NTP)
  float iuv, a0, tamb, tobj, q, obt, iuv_max;
  int nivel, alarma, n;
  bool ir;
};
static Envio cola[COLA_MAX];
static int cola_ini = 0, cola_n = 0;
static uint32_t descartadas = 0;

static uint32_t t_ult_intento = 0;
static bool hubo_intento = false;
static int ult_http = 0;
static uint32_t envios_ok = 0, envios_mal = 0;

static WebServer server(80);
static uint32_t t_wifi = 0;
static bool mdns_ok = false;

// =====================================================================
//  Lectura y validación de la línea de la Nucleo
// =====================================================================
static float iuv_de(float a0) {
  float x = (a0 - UV_CERO) / UV_A;
  return (x <= 0.0f) ? 0.0f : powf(x, 1.0f / UV_B);
}

static bool num(const char *s, float *v) {
  if (!s || !*s) return false;
  char *fin;
  *v = strtof(s, &fin);
  return *fin == '\0' && isfinite(*v);
}

static bool en(float v, float lo, float hi) { return v >= lo && v <= hi; }

static bool parsear(char *linea, Lectura *L) {
  // quitar \r final
  size_t len = strlen(linea);
  while (len && (linea[len - 1] == '\r' || linea[len - 1] == ' ')) linea[--len] = '\0';
  if (strncmp(linea, "D,", 2) != 0) return false;

  float v[11];
  int k = 0;
  char *p = linea + 2;
  while (k < 11) {
    char *coma = strchr(p, ',');
    if (coma) *coma = '\0';
    if (!num(p, &v[k])) return false;
    k++;
    if (!coma) break;
    p = coma + 1;
  }
  if (k != 11 || strchr(p, ',') != nullptr) return false;   // exactamente 11 números

  L->t_nucleo = (uint32_t)v[0];
  L->a0 = v[1]; L->vuv = v[2]; L->nivel = (int)v[3];
  L->obt = v[4]; L->aguja = v[5]; L->tamb = v[6]; L->tobj = v[7]; L->q = v[8];
  L->buzzer = (int)v[9]; L->disc = (int)v[10];

  if (!en(L->a0, 0, 3400) || !en(L->vuv, -1, 4)) return false;
  if (v[3] != L->nivel || !en(L->nivel, 0, 3)) return false;
  if (!en(L->obt, 0, 180) || !en(L->aguja, 0, 180)) return false;
  if ((L->buzzer != 0 && L->buzzer != 1) || (L->disc != 0 && L->disc != 1)) return false;
  L->ir_ok = (L->tamb > -998.0f && L->tobj > -998.0f);
  if (L->ir_ok && (!en(L->tamb, -40, 125) || !en(L->tobj, -70, 380) || !en(L->q, -2000, 5000))) return false;
  L->iuv = iuv_de(L->a0);
  return true;
}

static void acumular(const Lectura &L) {
  if (acc.n == 0) { acc = Acum(); acc.nivel_max = 0; acc.iuv_max = 0; }
  acc.n++;
  acc.iuv += L.iuv; acc.a0 += L.a0; acc.obt += L.obt;
  if (L.iuv > acc.iuv_max) acc.iuv_max = L.iuv;
  if (L.nivel > acc.nivel_max) acc.nivel_max = L.nivel;
  if (L.nivel == 3 || L.buzzer) acc.alarma = true;
  if (L.ir_ok) { acc.n_ir++; acc.tamb += L.tamb; acc.tobj += L.tobj; acc.q += L.q; }
}

static float angulo_de(int ap) { return OBT_CERRADO - (OBT_CERRADO - OBT_LIBRE) * ap / 100.0f; }

static void a_nucleo(const char *c) {   // un comando por línea, terminado en \r\n
  Serial1.print(c);
  Serial1.print("\r\n");
  cmds_enviados++;
  Serial.printf("[CMD] -> Nucleo: %s\n", c);
}

static void mandar_apertura(int ap) {
  char c[16];
  snprintf(c, sizeof(c), "p %.1f", angulo_de(ap));
  a_nucleo(c);
}

// Modo protección: con cada lectura válida, si IUV >= 3 se cierra 5 % (como el VI).
static void proteccion(const Lectura &L) {
  if (!prot || L.iuv < 3.0f || ap_prot <= 0) return;
  ap_prot -= 5;
  if (ap_prot < 0) ap_prot = 0;
  mandar_apertura(ap_prot);
}

static void guardar_hist(const Lectura &L) {
  if (hist_cnt > 0 && millis() - t_hist < HIST_MS) return;
  t_hist = millis();
  PuntoHist &p = hist[(hist_ini + hist_cnt) % HIST_N];
  p.t_s = millis() / 1000;
  p.iuv = L.iuv;
  p.tobj = L.ir_ok ? L.tobj : NAN;
  p.tamb = L.ir_ok ? L.tamb : NAN;
  if (hist_cnt < HIST_N) hist_cnt++; else hist_ini = (hist_ini + 1) % HIST_N;
}

static void leer_nucleo() {
  static char buf[160];
  static size_t n = 0;
  while (Serial1.available()) {
    char c = (char)Serial1.read();
    if (c == '\n') {
      buf[n] = '\0';
      Lectura L;
      if (n > 0 && parsear(buf, &L)) {
        ult = L; hay_ult = true; t_ult_ms = millis(); lineas_ok++;
        acumular(L);
        guardar_hist(L);
        proteccion(L);
      } else if (n > 0) {
        lineas_malas++;
      }
      n = 0;
    } else if (n < sizeof(buf) - 1) {
      buf[n++] = c;
    } else {
      n = 0; lineas_malas++;   // línea demasiado larga: basura
    }
  }
}

// =====================================================================
//  Cola y ThingSpeak
// =====================================================================
static void cerrar_ventana() {
  if (acc.n == 0) return;   // sin datos de la Nucleo: no se inventa nada
  Envio e;
  e.t_ms = millis();
  e.n = acc.n;
  e.iuv = acc.iuv / acc.n; e.a0 = acc.a0 / acc.n; e.obt = acc.obt / acc.n;
  e.iuv_max = acc.iuv_max; e.nivel = acc.nivel_max; e.alarma = acc.alarma ? 1 : 0;
  e.ir = acc.n_ir > 0;
  if (e.ir) { e.tamb = acc.tamb / acc.n_ir; e.tobj = acc.tobj / acc.n_ir; e.q = acc.q / acc.n_ir; }
  if (cola_n == COLA_MAX) { cola_ini = (cola_ini + 1) % COLA_MAX; cola_n--; descartadas++; }
  cola[(cola_ini + cola_n) % COLA_MAX] = e;
  cola_n++;
  acc.n = 0;
}

static bool hora_ok() { return time(nullptr) > 1700000000; }

static String campos_url(const Envio &e) {
  String s = "&field1=" + String(e.iuv, 2) + "&field2=" + String(e.nivel) + "&field3=" + String(e.a0, 1);
  if (e.ir) s += "&field4=" + String(e.tobj, 2) + "&field5=" + String(e.tamb, 2) + "&field6=" + String(e.q, 1);
  s += "&field7=" + String(e.obt, 1) + "&field8=" + String(e.alarma);
  s += "&status=IUVmax%3D" + String(e.iuv_max, 2) + "%20n%3D" + String(e.n);
  return s;
}

static String campos_json(const Envio &e) {
  String s = "\"field1\":" + String(e.iuv, 2) + ",\"field2\":" + String(e.nivel) + ",\"field3\":" + String(e.a0, 1);
  if (e.ir) s += ",\"field4\":" + String(e.tobj, 2) + ",\"field5\":" + String(e.tamb, 2) + ",\"field6\":" + String(e.q, 1);
  s += ",\"field7\":" + String(e.obt, 1) + ",\"field8\":" + String(e.alarma);
  s += ",\"status\":\"IUVmax=" + String(e.iuv_max, 2) + " n=" + String(e.n) + "\"";
  return s;
}

static void quitar_de_cola(int k) { cola_ini = (cola_ini + k) % COLA_MAX; cola_n -= k; }

// Envía una entrada (update normal) o un lote con hora (bulk_update). Devuelve true si salió bien.
static bool enviar() {
  WiFiClientSecure cli;
  cli.setInsecure();   // cifrado TLS sin validar el certificado (suficiente para este proyecto)
  HTTPClient http;
  http.setTimeout(8000);
  bool ok = false;

  if (cola_n == 1 || !hora_ok()) {
    // Sin NTP no hay hora para las viejas: se sube la más reciente y se descartan las demás.
    if (cola_n > 1) { descartadas += cola_n - 1; quitar_de_cola(cola_n - 1); }
    const Envio &e = cola[cola_ini];
    String url = "https://api.thingspeak.com/update?api_key=" + String(TS_WRITE_KEY) + campos_url(e);
    if (http.begin(cli, url)) {
      ult_http = http.GET();
      String r = http.getString();
      ok = (ult_http == 200 && r.toInt() > 0);   // ThingSpeak responde el número de entrada (0 = rechazada)
      http.end();
    }
    if (ok) quitar_de_cola(1);
  } else {
    int k = cola_n < LOTE_MAX ? cola_n : LOTE_MAX;
    time_t ahora = time(nullptr);
    uint32_t ms = millis();
    String js = "{\"write_api_key\":\"" + String(TS_WRITE_KEY) + "\",\"updates\":[";
    for (int i = 0; i < k; i++) {
      const Envio &e = cola[(cola_ini + i) % COLA_MAX];
      time_t t = ahora - (time_t)((ms - e.t_ms) / 1000UL);
      struct tm g; gmtime_r(&t, &g);
      char iso[32]; strftime(iso, sizeof(iso), "%Y-%m-%dT%H:%M:%SZ", &g);
      if (i) js += ",";
      js += "{\"created_at\":\"" + String(iso) + "\"," + campos_json(e) + "}";
    }
    js += "]}";
    String url = "https://api.thingspeak.com/channels/" + String(TS_CHANNEL_ID) + "/bulk_update.json";
    if (http.begin(cli, url)) {
      http.addHeader("Content-Type", "application/json");
      ult_http = http.POST(js);
      String r = http.getString();
      ok = (ult_http == 200 || ult_http == 202) && r.indexOf("true") >= 0;
      http.end();
    }
    if (ok) quitar_de_cola(k);
  }
  if (ok) envios_ok++; else envios_mal++;
  Serial.printf("[TS] %s (HTTP %d), en cola: %d\n", ok ? "enviado" : "FALLO", ult_http, cola_n);
  return ok;
}

static void gestionar_thingspeak() {
  uint32_t ahora = millis();
  bool puede = !hubo_intento || ahora - t_ult_intento >= MIN_TS_MS;   // límite de 15 s de ThingSpeak
  // Cerrar la ventana: cada 20 s, o antes si hay alarma y ya se puede escribir.
  bool alarma = acc.n > 0 && acc.alarma && (ahora - t_ventana >= 2000);
  if (ahora - t_ventana >= PERIODO_TS_MS || (alarma && puede)) {
    cerrar_ventana();
    t_ventana = ahora;
  }
  if (cola_n == 0 || WiFi.status() != WL_CONNECTED || !puede) return;
  enviar();
  t_ult_intento = millis();   // tras éxito o fallo se esperan 15 s
  hubo_intento = true;
}

// =====================================================================
//  Wi-Fi
// =====================================================================
static void gestionar_wifi() {
  static bool estaba = false;
  bool con = WiFi.status() == WL_CONNECTED;
  if (con && !estaba) {
    Serial.print("[WiFi] conectado, IP: "); Serial.println(WiFi.localIP());
    configTime(0, 0, "pool.ntp.org", "time.google.com");
    if (!mdns_ok && MDNS.begin("radiometro")) { MDNS.addService("http", "tcp", 80); mdns_ok = true; }
  }
  if (!con && estaba) Serial.println("[WiFi] desconectado, guardando en cola");
  estaba = con;
  // El ESP32 ya reintenta solo (setAutoReconnect); esto es un respaldo cada 30 s si se quedó quieto.
  if (!con && millis() - t_wifi > 30000) {
    t_wifi = millis();
    wl_status_t st = WiFi.status();
    if (st == WL_DISCONNECTED || st == WL_CONNECT_FAILED || st == WL_NO_SSID_AVAIL || st == WL_CONNECTION_LOST)
      WiFi.reconnect();
  }
}

// =====================================================================
//  Página web en vivo
// =====================================================================
static const char PAGINA[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="es"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Radiómetro UV/IR</title>
<style>
body{font-family:system-ui,sans-serif;margin:0;background:#f4f5f7;color:#1d2330}
header{background:#1d2330;color:#fff;padding:14px 18px}h1{font-size:20px;margin:0}
#est{font-size:13px;opacity:.8;margin-top:4px}
main{display:grid;grid-template-columns:repeat(auto-fit,minmax(160px,1fr));gap:12px;padding:16px}
.c{background:#fff;border-radius:10px;padding:14px;box-shadow:0 1px 3px #0002}
.l{font-size:13px;color:#5a6170}.v{font-size:30px;font-weight:600;margin-top:4px}.u{font-size:14px;color:#5a6170}
#nivel{border-left:8px solid #999}
button{font-size:15px;padding:9px 12px;margin:3px;border:0;border-radius:8px;background:#1d2330;color:#fff}
button.on{background:#b00020}#alarma{display:none;background:#b00020;color:#fff;padding:12px 18px;font-weight:600}
</style></head><body>
<header><h1>Radiómetro UV/IR</h1><div id="est">conectando…</div></header>
<div id="alarma">ALARMA: nivel UV extremo / buzzer activo</div>
<main>
<div class="c" id="nivel"><div class="l">Nivel UV</div><div class="v" id="niv">–</div></div>
<div class="c"><div class="l">Índice UV</div><div class="v" id="iuv">–</div></div>
<div class="c"><div class="l">A0</div><div class="v"><span id="a0">–</span> <span class="u">mV</span></div></div>
<div class="c"><div class="l">TOBJ (calibrada)</div><div class="v"><span id="tobj">–</span> <span class="u">°C</span></div></div>
<div class="c"><div class="l">TAMB</div><div class="v"><span id="tamb">–</span> <span class="u">°C</span></div></div>
<div class="c"><div class="l">q neta</div><div class="v"><span id="q">–</span> <span class="u">W/m²</span></div></div>
<div class="c"><div class="l">Obturador</div><div class="v"><span id="obt">–</span> <span class="u">°</span></div></div>
<div class="c"><div class="l">ThingSpeak</div><div class="v" style="font-size:16px" id="ts">–</div></div>
</main>
<section class="c" style="margin:0 16px 12px">
<div class="l">Índice UV · últimos 10 min</div><canvas id="gu" style="width:100%;height:180px"></canvas>
</section>
<section class="c" style="margin:0 16px 12px">
<div class="l">Temperaturas IR · últimos 10 min · <span style="color:#c62828">■ TOBJ</span> <span style="color:#1565c0">■ TAMB</span></div>
<canvas id="gt" style="width:100%;height:180px"></canvas>
</section>
<section class="c" style="margin:0 16px 16px">
<div class="l" style="margin-bottom:8px">Control (se envía a la Nucleo)</div>
<button onclick="cmd('silenciar')">Silenciar buzzer</button>
<button onclick="cmd('proteger')" id="bp">Modo protección</button>
<button onclick="cmd('restablecer')">Restablecer obturador</button>
<div style="margin-top:12px">Apertura obturador: <b id="apv">100</b> %
<input type="range" min="0" max="100" step="5" value="100" id="ap" style="width:100%"
 oninput="$('apv').textContent=this.value" onchange="cmd('apertura',this.value)"></div>
<div style="margin-top:8px">Buzzer automático:
<button onclick="cmd('auto_on')">Activar</button><button onclick="cmd('auto_off')">Desactivar</button></div>
<div class="l" id="cmdr" style="margin-top:8px"></div>
</section>
<script>
const COL=['#2e7d32','#f9a825','#ef6c00','#b00020'];
const $=id=>document.getElementById(id);
async function act(){
 try{
  const d=await (await fetch('/datos',{cache:'no-store'})).json();
  if(!d.ok){$('est').textContent='Sin datos de la Nucleo (revisar cable PC6 → IO4)';}
  else{
   $('est').textContent='En vivo · líneas OK '+d.lok+' · malas '+d.lmal;
   $('niv').textContent=d.nivel_txt;$('nivel').style.borderLeftColor=COL[d.nivel];
   $('iuv').textContent=d.iuv.toFixed(1);$('a0').textContent=d.a0.toFixed(0);
   $('tobj').textContent=d.ir?d.tobj.toFixed(2):'—';$('tamb').textContent=d.ir?d.tamb.toFixed(2):'—';
   $('q').textContent=d.ir?d.q.toFixed(1):'—';$('obt').textContent=d.obt.toFixed(1);
   $('alarma').style.display=(d.nivel==3||d.buzzer)?'block':'none';
   $('bp').className=d.prot?'on':'';$('bp').textContent=d.prot?('Protección ON ('+d.ap_prot+' %)'):'Modo protección';
   if(!tocando&&!d.prot){$('ap').value=d.ap;$('apv').textContent=d.ap;}
   const ah=Date.now();
   if(!pts.length||ah-pts[pts.length-1].t>=2000){pts.push({t:ah,iuv:d.iuv,tobj:d.ir?d.tobj:null,tamb:d.ir?d.tamb:null});recortar();dibujar();}
  }
  $('ts').textContent=(d.ts_ok?'OK':'—')+' · en cola '+d.cola+' · env. '+d.env_ok+'/'+(d.env_ok+d.env_mal);
 }catch(e){$('est').textContent='Sin conexión con el ESP32';}
}
let tocando=false;
$('ap').addEventListener('pointerdown',()=>tocando=true);$('ap').addEventListener('pointerup',()=>tocando=false);
async function cmd(a,v){
 try{const r=await (await fetch('/cmd?accion='+a+(v!==undefined?'&v='+v:''),{method:'POST'})).json();
  $('cmdr').textContent=r.ok?('Enviado: '+r.cmd):('Error: '+r.error);}catch(e){$('cmdr').textContent='Sin conexión';}
}
// ---- Gráficas: historial de 10 min (el ESP32 guarda un punto cada 2 s) ----
const VENT=600000;let pts=[];
function recortar(){const lim=Date.now()-VENT;while(pts.length&&pts[0].t<lim)pts.shift();}
function lienzo(id){const c=$(id),r=window.devicePixelRatio||1,w=c.clientWidth,h=c.clientHeight;
 c.width=w*r;c.height=h*r;const g=c.getContext('2d');g.scale(r,r);return{g,w,h};}
function grafica(id,series,ymin,ymax,bandas){
 const {g,w,h}=lienzo(id),L=36,R=8,T=8,B=20,ahora=Date.now();
 const X=t=>L+(t-(ahora-VENT))/VENT*(w-L-R),Y=v=>T+(1-(v-ymin)/(ymax-ymin))*(h-T-B);
 g.clearRect(0,0,w,h);g.font='11px system-ui';
 if(bandas)bandas.forEach(b=>{g.fillStyle=b.c;g.fillRect(L,Y(Math.min(b.hi,ymax)),w-L-R,Y(b.lo)-Y(Math.min(b.hi,ymax)));});
 const paso=(ymax-ymin)>20?10:(ymax-ymin)>8?2:1;
 for(let v=Math.ceil(ymin/paso)*paso;v<=ymax;v+=paso){g.strokeStyle='#e3e5ea';g.beginPath();g.moveTo(L,Y(v));g.lineTo(w-R,Y(v));g.stroke();
  g.fillStyle='#5a6170';g.textAlign='right';g.fillText(v,L-4,Y(v)+4);}
 g.textAlign='center';[10,8,6,4,2,0].forEach(m=>g.fillText(m?('-'+m+' min'):'ahora',X(ahora-m*60000),h-5));
 series.forEach(s=>{g.strokeStyle=s.c;g.lineWidth=2;g.beginPath();let on=false;
  pts.forEach(p=>{const v=p[s.k];if(v===null||v===undefined||isNaN(v)){on=false;return;}
   if(!on){g.moveTo(X(p.t),Y(v));on=true;}else g.lineTo(X(p.t),Y(v));});g.stroke();});
}
function dibujar(){
 const iu=pts.map(p=>p.iuv);const umax=Math.max(12,Math.ceil(Math.max(0,...iu)+1));
 grafica('gu',[{k:'iuv',c:'#1d2330'}],0,umax,[{lo:0,hi:3,c:'#2e7d3222'},{lo:3,hi:6,c:'#f9a82533'},{lo:6,hi:11,c:'#ef6c0033'},{lo:11,hi:99,c:'#b0002033'}]);
 const tv=[];pts.forEach(p=>{if(p.tobj!==null&&!isNaN(p.tobj))tv.push(p.tobj);if(p.tamb!==null&&!isNaN(p.tamb))tv.push(p.tamb);});
 let tmin=tv.length?Math.floor(Math.min(...tv)-1):20,tmax=tv.length?Math.ceil(Math.max(...tv)+1):35;if(tmax-tmin<4){tmax+=2;tmin-=2;}
 grafica('gt',[{k:'tobj',c:'#c62828'},{k:'tamb',c:'#1565c0'}],tmin,tmax);
}
async function historia(){
 try{const h=await (await fetch('/historia',{cache:'no-store'})).json();const ah=Date.now();
  pts=h.p.map(q=>({t:ah-(h.ahora-q[0])*1000,iuv:q[1],tobj:q[2],tamb:q[3]}));recortar();dibujar();}catch(e){}
}
window.addEventListener('resize',dibujar);
historia().then(()=>{setInterval(act,500);act();});
</script></body></html>)HTML";

// Acción de control (la usan la página local y el control remoto por TalkBack).
// Devuelve "" si salió bien (c = lo que se hizo) o el texto del error.
static String ejecutar_accion(const String &a, bool hay_v, long v, String &c) {
  if (a == "silenciar") { c = "s 0"; }
  else if (a == "auto_on") { c = "a 1"; }
  else if (a == "auto_off") { c = "a 0"; }
  else if (a == "proteger") { prot = true; ap_prot = ap_usuario; c = "(protección activada)"; }
  else if (a == "restablecer") { prot = false; mandar_apertura(ap_usuario); c = "p (apertura " + String(ap_usuario) + " %)"; }
  else if (a == "apertura") {
    if (!hay_v || v < 0 || v > 100) return "apertura 0-100";
    ap_usuario = (int)v;
    if (prot) c = "(en protección: se aplica al restablecer)";
    else { mandar_apertura(ap_usuario); c = "p " + String(angulo_de(ap_usuario), 1); }
  } else return "accion desconocida";
  if (c.length() && c[0] != '(' && c[0] != 'p') a_nucleo(c.c_str());
  return "";
}

static void web_cmd() {
  String c;
  String err = ejecutar_accion(server.arg("accion"), server.hasArg("v"), server.arg("v").toInt(), c);
  if (err.length()) { server.send(400, "application/json", "{\"ok\":false,\"error\":\"" + err + "\"}"); return; }
  server.send(200, "application/json", "{\"ok\":true,\"cmd\":\"" + c + "\"}");
}

// =====================================================================
//  Control remoto: ThingSpeak TalkBack
//  La página de control (control_remoto.html) pone comandos en la cola
//  ("silenciar", "auto_on", "auto_off", "proteger", "restablecer", "apertura 60").
//  Cada TB_MS el ESP32 saca el siguiente y lo ejecuta como si viniera de la página local.
//  Los comandos con más de TB_VIEJO_S de antigüedad se descartan (por si el ESP32 estuvo apagado).
// =====================================================================
#define TB_MS        3000
#define TB_VIEJO_S   120
static uint32_t t_tb = 0;
static uint32_t tb_ok = 0, tb_desc = 0;

static time_t iso_a_epoch(const String &s) {   // "2026-12-17T18:44:21Z" (UTC)
  struct tm g = {};
  if (sscanf(s.c_str(), "%d-%d-%dT%d:%d:%d", &g.tm_year, &g.tm_mon, &g.tm_mday, &g.tm_hour, &g.tm_min, &g.tm_sec) != 6) return 0;
  g.tm_year -= 1900; g.tm_mon -= 1;
  // timegm no está en todas las versiones: días desde 1970 a mano
  int y = g.tm_year + 1900, m = g.tm_mon + 1;
  if (m <= 2) { y--; m += 12; }
  long dias = 365L * y + y / 4 - y / 100 + y / 400 + (153 * (m - 3) + 2) / 5 + g.tm_mday - 719469L;
  return (time_t)(dias * 86400L + g.tm_hour * 3600L + g.tm_min * 60L + g.tm_sec);
}

static String campo_json(const String &js, const char *k) {   // valor de texto de "k":"..."
  String pat = String("\"") + k + "\":\"";
  int i = js.indexOf(pat);
  if (i < 0) return "";
  i += pat.length();
  int f = js.indexOf('"', i);
  return f < 0 ? "" : js.substring(i, f);
}

static void gestionar_talkback() {
#ifdef TB_ID
  if (WiFi.status() != WL_CONNECTED || millis() - t_tb < TB_MS) return;
  t_tb = millis();
  WiFiClientSecure cli;
  cli.setInsecure();
  HTTPClient http;
  http.setTimeout(5000);
  String url = "https://api.thingspeak.com/talkbacks/" + String(TB_ID) + "/commands/execute.json";
  if (!http.begin(cli, url)) return;
  http.addHeader("Content-Type", "application/x-www-form-urlencoded");
  int cod = http.POST("api_key=" + String(TB_KEY));
  String r = http.getString();
  http.end();
  if (cod != 200) return;
  String cmd = campo_json(r, "command_string");
  if (!cmd.length()) return;   // cola vacía ("{}")
  cmd.trim();
  time_t creado = iso_a_epoch(campo_json(r, "created_at"));
  if (hora_ok() && creado > 0 && time(nullptr) - creado > TB_VIEJO_S) {
    tb_desc++;
    Serial.printf("[TB] descartado por viejo: %s\n", cmd.c_str());
    return;
  }
  int sp = cmd.indexOf(' ');
  String a = sp < 0 ? cmd : cmd.substring(0, sp);
  String v = sp < 0 ? "" : cmd.substring(sp + 1);
  String c;
  String err = ejecutar_accion(a, v.length() > 0, v.toInt(), c);
  if (err.length()) Serial.printf("[TB] rechazado '%s': %s\n", cmd.c_str(), err.c_str());
  else { tb_ok++; Serial.printf("[TB] remoto: %s -> %s\n", cmd.c_str(), c.c_str()); }
#endif
}

static void web_raiz() { server.send_P(200, "text/html; charset=utf-8", PAGINA); }

static void web_datos() {
  bool ok = hay_ult && (millis() - t_ult_ms < SIN_DATOS_MS);
  char j[520];
  snprintf(j, sizeof(j),
           "{\"ok\":%s,\"iuv\":%.2f,\"nivel\":%d,\"nivel_txt\":\"%s\",\"a0\":%.1f,\"ir\":%s,\"tobj\":%.2f,\"tamb\":%.2f,"
           "\"q\":%.1f,\"obt\":%.1f,\"buzzer\":%d,\"disc\":%d,\"lok\":%lu,\"lmal\":%lu,\"cola\":%d,"
           "\"env_ok\":%lu,\"env_mal\":%lu,\"ts_ok\":%s,\"http\":%d,\"prot\":%s,\"ap\":%d,\"ap_prot\":%d,\"cmds\":%lu}",
           ok ? "true" : "false", ult.iuv, ult.nivel, NIVELES[ult.nivel & 3], ult.a0, ult.ir_ok ? "true" : "false",
           ult.tobj, ult.tamb, ult.q, ult.obt, ult.buzzer, ult.disc,
           (unsigned long)lineas_ok, (unsigned long)lineas_malas, cola_n,
           (unsigned long)envios_ok, (unsigned long)envios_mal,
           (envios_ok && (ult_http == 200 || ult_http == 202)) ? "true" : "false", ult_http,
           prot ? "true" : "false", ap_usuario, ap_prot, (unsigned long)cmds_enviados);
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", j);
}

static void web_historia() {
  String s;
  s.reserve(hist_cnt * 34 + 40);
  s = "{\"ahora\":" + String(millis() / 1000) + ",\"p\":[";
  char b[48];
  for (int i = 0; i < hist_cnt; i++) {
    const PuntoHist &p = hist[(hist_ini + i) % HIST_N];
    if (isnan(p.tobj)) snprintf(b, sizeof(b), "%s[%lu,%.2f,null,null]", i ? "," : "", (unsigned long)p.t_s, p.iuv);
    else snprintf(b, sizeof(b), "%s[%lu,%.2f,%.2f,%.2f]", i ? "," : "", (unsigned long)p.t_s, p.iuv, p.tobj, p.tamb);
    s += b;
  }
  s += "]}";
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", s);
}

// =====================================================================
void setup() {
  Serial.begin(115200);
  Serial1.setRxBufferSize(1024);
  Serial1.begin(BAUD_NUCLEO, SERIAL_8N1, PIN_RX, PIN_TX);
  delay(300);
  Serial.println("\nRadiometro UV/IR - ESP32-C5");

  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  t_wifi = millis();

  server.on("/", web_raiz);
  server.on("/datos", web_datos);
  server.on("/historia", web_historia);
  server.on("/cmd", HTTP_POST, web_cmd);
  server.begin();
  t_ventana = millis();
}

void loop() {
  leer_nucleo();
  gestionar_wifi();
  server.handleClient();
  gestionar_thingspeak();
  gestionar_talkback();

  static uint32_t t_log = 0;   // resumen por el monitor serie cada 5 s
  if (millis() - t_log > 5000) {
    t_log = millis();
    if (hay_ult)
      Serial.printf("IUV=%.2f nivel=%s A0=%.0f TOBJ=%.2f TAMB=%.2f | ok=%lu malas=%lu | WiFi=%s %s | cola=%d\n",
                    ult.iuv, NIVELES[ult.nivel & 3], ult.a0, ult.tobj, ult.tamb,
                    (unsigned long)lineas_ok, (unsigned long)lineas_malas,
                    WiFi.status() == WL_CONNECTED ? "si" : "no",
                    WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString().c_str() : "", cola_n);
    else
      Serial.println("Esperando datos de la Nucleo por IO4...");
  }
}
