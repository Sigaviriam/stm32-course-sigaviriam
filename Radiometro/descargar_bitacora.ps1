# Descarga la bitácora autónoma de la Nucleo (comando g) y la convierte al mismo formato CSV que
# registrar_a0.ps1, para usarla directamente con calibrar_uv_cams.ps1.
#
# Uso (con la Nucleo conectada al PC y SIN otro programa usando el puerto):
#   .\descargar_bitacora.ps1 -Inicio "2026-12-15 07:42"            # última sesión
#   .\descargar_bitacora.ps1 -Inicio "2026-12-15 07:42" -Sesion 3  # una sesión concreta
#
# -Inicio = fecha y hora a la que se conectó la Nucleo al power bank (anótala al conectarla).
# Cada registro de la placa es el promedio del minuto (m-1, m] desde el encendido; aquí se le
# asigna la hora del centro de ese minuto.
param(
    [Parameter(Mandatory = $true)][string]$Inicio,
    [int]$Sesion = 0,                       # 0 = la última sesión que tenga datos
    [string]$Puerto = "COM3",
    [string]$Archivo = "",
    [string]$Crudo = "bitacora_cruda.csv"   # copia de todo lo que mandó la placa
)
$ci = [System.Globalization.CultureInfo]::InvariantCulture
$t0 = [datetime]::ParseExact($Inicio, "yyyy-MM-dd HH:mm", $ci)
if (-not $Archivo) { $Archivo = "registro_bitacora_{0}.csv" -f $t0.ToString("yyyy-MM-dd") }

$p = New-Object System.IO.Ports.SerialPort $Puerto, 115200
$p.ReadTimeout = 5000
$p.NewLine = "`n"
$p.Open()
Start-Sleep -Milliseconds 300
$p.DiscardInBuffer()
$p.Write("g`r")
$lineas = New-Object System.Collections.Generic.List[string]
$dentro = $false
$limite = (Get-Date).AddSeconds(60)
while ((Get-Date) -lt $limite) {
    try { $l = $p.ReadLine().Trim() } catch { break }
    if ($l -eq "BITACORA_INICIO") { $dentro = $true; continue }
    if (-not $dentro) { continue }
    if ($l -like "BITACORA_FIN*") { Write-Host $l; break }
    if ($l -match '^\d+,\d+,') { $lineas.Add($l) }
}
$p.Close()
if ($lineas.Count -eq 0) { throw "La placa no mandó registros (¿puerto ocupado o bitácora vacía?)." }

("sesion,minuto,A0_prom_mV,A0_min_mV,A0_max_mV") | Out-File $Crudo -Encoding utf8
$lineas | Add-Content -Path $Crudo -Encoding utf8

$filas = $lineas | ForEach-Object {
    $c = $_.Split(',')
    [pscustomobject]@{ ses = [int]$c[0]; min = [int]$c[1]; prom = [double]::Parse($c[2], $ci);
                       lo = [int]$c[3]; hi = [int]$c[4] }
}
$sesiones = $filas | Group-Object ses | ForEach-Object {
    [pscustomobject]@{ Sesion = [int]$_.Name; Registros = $_.Count;
                       Minutos = ($_.Group | Measure-Object min -Maximum).Maximum }
}
Write-Host "Sesiones en la placa:"; $sesiones | Format-Table -AutoSize | Out-String | Write-Host
if ($Sesion -eq 0) { $Sesion = ($sesiones | Sort-Object Sesion | Select-Object -Last 1).Sesion }
$sel = @($filas | Where-Object { $_.ses -eq $Sesion })
if ($sel.Count -eq 0) { throw "No hay registros de la sesión $Sesion." }

"fecha_hora,n,A0_prom_mV,A0_min_mV,A0_max_mV,V_UV_prom_V,nivel,saturado" | Out-File $Archivo -Encoding utf8
foreach ($r in $sel) {
    $t = $t0.AddSeconds($r.min * 60 - 30)
    $vuv = ($r.prom / 1000 + 1.983 * 1.43) / 2.983
    $sat = [int]($r.hi -ge 3250)
    $fila = "{0},{1},{2},{3},{4},{5},{6},{7}" -f $t.ToString("yyyy-MM-dd HH:mm:ss"), 240,
            $r.prom.ToString("0.0", $ci), $r.lo, $r.hi, $vuv.ToString("0.0000", $ci), "-", $sat
    Add-Content -Path $Archivo -Value $fila -Encoding utf8
}
Write-Host ("Sesión {0}: {1} minutos, de {2} a {3}. Guardado en {4}" -f $Sesion, $sel.Count,
    $t0.AddMinutes(($sel[0].min) - 1).ToString("HH:mm"), $t0.AddMinutes($sel[-1].min).ToString("HH:mm"), $Archivo)
