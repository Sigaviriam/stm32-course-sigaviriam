# Calibra el radiómetro UV contra el índice UV de CAMS (Copernicus), servido por Open-Meteo.
#
# Uso (en la carpeta Radiometro):
#   powershell -ExecutionPolicy Bypass -File .\calibrar_uv_cams.ps1 registro_uv_2026-12-15_0700.csv
#   (se pueden dar varios CSV separados por comas)
#
# Qué hace:
#   1. Lee los CSV de registrar_uv.ps1 (una fila cada 10 s con A0 promediado).
#   2. Baja de Open-Meteo el IUV horario de CAMS para esos días en El Volador:
#        uv_index            -> con las nubes que pronosticó el modelo
#        uv_index_clear_sky  -> si el cielo estuviera despejado
#   3. Para cada hora en punto promedia tus filas en una ventana de +/- 5 min (descarta sat > 0).
#   4. Ajusta A0 = z + k * IUV por mínimos cuadrados con las dos referencias e imprime
#      k, z, sus incertidumbres y R². Guarda la tabla emparejada en pares_uv_cams.csv.
#
# Usa la referencia "despejado" solo con datos de horas en que el cielo estuvo realmente despejado
# (puedes filtrar con -SoloHoras). Las nubes del modelo (40 km de resolución) casi nunca coinciden
# con las que pasan sobre el campus.
#
# Datos: CAMS global atmospheric composition forecasts (Copernicus Atmosphere Monitoring Service),
# vía Open-Meteo (https://open-meteo.com). Hay que citar a ambos.

param(
    [Parameter(Mandatory = $true)][string[]]$Registros,
    [double]$Latitud = 6.261,           # campus El Volador, Universidad Nacional
    [double]$Longitud = -75.578,
    [int]$VentanaMin = 5,
    [string[]]$SoloHoras = @(),         # p. ej. "2026-12-15T09:00","2026-12-15T10:00" (horas despejadas)
    [string]$Salida = "pares_uv_cams.csv"
)

$ci = [Globalization.CultureInfo]::InvariantCulture

# --- 1. Registro del radiómetro ---
$filas = foreach ($f in $Registros) { Import-Csv $f }
# Acepta los dos formatos: registrar_uv.ps1 (A0_mV, sat) y registrar_a0.ps1 (A0_prom_mV, saturado).
$filas = $filas | Where-Object {
    $s = if ($null -ne $_.sat) { $_.sat } else { $_.saturado }
    [int]$s -eq 0
} | ForEach-Object {
    $a = if ($null -ne $_.A0_mV) { $_.A0_mV } else { $_.A0_prom_mV }
    [pscustomobject]@{
        t  = [datetime]::ParseExact($_.fecha_hora, "yyyy-MM-dd HH:mm:ss", $ci)
        a0 = [double]::Parse($a, $ci)
    }
}
if (-not $filas) { throw "No hay filas validas (sin saturar) en los registros." }
$ini = ($filas | Measure-Object -Property t -Minimum).Minimum.ToString("yyyy-MM-dd")
$fin = ($filas | Measure-Object -Property t -Maximum).Maximum.ToString("yyyy-MM-dd")
Write-Host "Registro: $($filas.Count) filas sin saturar, del $ini al $fin"

# --- 2. IUV de CAMS ---
$lat = $Latitud.ToString($ci); $lon = $Longitud.ToString($ci)
$url = "https://air-quality-api.open-meteo.com/v1/air-quality?latitude=$lat&longitude=$lon" +
       "&hourly=uv_index,uv_index_clear_sky&timezone=America%2FBogota&start_date=$ini&end_date=$fin"
$r = Invoke-RestMethod $url
Write-Host ("CAMS: punto de malla {0}, {1} (altura del modelo {2} m)" -f $r.latitude, $r.longitude, $r.elevation)

# --- 3. Emparejar hora a hora ---
$pares = for ($i = 0; $i -lt $r.hourly.time.Count; $i++) {
    $hora = [datetime]::ParseExact($r.hourly.time[$i], "yyyy-MM-ddTHH:mm", $ci)
    if ($SoloHoras.Count -gt 0 -and $SoloHoras -notcontains $r.hourly.time[$i]) { continue }
    $iuv = $r.hourly.uv_index[$i]; $iuvd = $r.hourly.uv_index_clear_sky[$i]
    if ($null -eq $iuv -or $null -eq $iuvd) { continue }
    $sel = @($filas | Where-Object { [math]::Abs(($_.t - $hora).TotalMinutes) -le $VentanaMin })
    if ($sel.Count -lt 10) { continue }                       # al menos ~100 s de datos
    $prom = ($sel | Measure-Object -Property a0 -Average).Average   # (PowerShell 5.1 no trae -StandardDeviation)
    $ss = 0.0; foreach ($s in $sel) { $ss += ($s.a0 - $prom) * ($s.a0 - $prom) }
    [pscustomobject]@{
        hora = $r.hourly.time[$i]; IUV_cams = $iuv; IUV_despejado = $iuvd
        A0_mV = [math]::Round($prom, 1); desv_mV = [math]::Round([math]::Sqrt($ss / ($sel.Count - 1)), 1); n = $sel.Count
    }
}
if (-not $pares -or @($pares).Count -lt 3) { throw "Menos de 3 horas emparejadas: registra más horas de sol." }
$pares | Export-Csv $Salida -NoTypeInformation -Encoding utf8
$pares | Format-Table -AutoSize | Out-String | Write-Host
Write-Host "Tabla guardada en $Salida"

# --- 4. Ajuste lineal A0 = z + k * IUV ---
function Get-Ajuste($x, $y) {
    $n = $x.Count
    $sx = ($x | Measure-Object -Sum).Sum; $sy = ($y | Measure-Object -Sum).Sum
    $sxx = 0.0; $sxy = 0.0; for ($i = 0; $i -lt $n; $i++) { $sxx += $x[$i] * $x[$i]; $sxy += $x[$i] * $y[$i] }
    $d = $n * $sxx - $sx * $sx
    if ($d -le 0) { return $null }
    $k = ($n * $sxy - $sx * $sy) / $d
    $z = ($sy - $k * $sx) / $n
    $sse = 0.0; $sst = 0.0; $my = $sy / $n
    for ($i = 0; $i -lt $n; $i++) { $e = $y[$i] - ($z + $k * $x[$i]); $sse += $e * $e; $sst += ($y[$i] - $my) * ($y[$i] - $my) }
    $s = if ($n -gt 2) { [math]::Sqrt($sse / ($n - 2)) } else { 0 }
    [pscustomobject]@{
        n = $n; k = $k; u_k = $s * [math]::Sqrt($n / $d); z = $z; u_z = $s * [math]::Sqrt($sxx / $d)
        R2 = if ($sst -gt 0) { 1 - $sse / $sst } else { 0 }; s_res = $s
    }
}

$y = [double[]]($pares | ForEach-Object { $_.A0_mV })
foreach ($ref in @(@("IUV_cams", "con nubes del modelo"), @("IUV_despejado", "cielo despejado"))) {
    $x = [double[]]($pares | ForEach-Object { $_.($ref[0]) })
    $a = Get-Ajuste $x $y
    if (-not $a) { Write-Host "Referencia $($ref[1]): no se puede ajustar (IUV sin variacion)"; continue }
    Write-Host ""
    Write-Host ("Referencia: {0} ({1})" -f $ref[0], $ref[1])
    Write-Host ("  k = {0:N1} +/- {1:N1} mV por unidad de IUV" -f $a.k, $a.u_k)
    Write-Host ("  z = {0:N1} +/- {1:N1} mV   (compárala con el cero medido tapando el sensor)" -f $a.z, $a.u_z)
    Write-Host ("  R² = {0:N4}   residuo típico = {1:N1} mV (~{2:N2} IUV)   n = {3}" -f $a.R2, $a.s_res, ($a.s_res / $a.k), $a.n)
    Write-Host ([string]::Format($ci, "  En la placa (comandos seriales): z {0:F1}   y   k {1:F1}", $a.z, $a.k))
}
