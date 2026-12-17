# Registra A0 y el nivel UV con la hora del PC, usando la salida normal de prueba_nivel_uv
# (líneas "Nivel: ... A0=xxxx mV ..." cada 500 ms). No necesita el firmware con el comando 'r'.
# Cada 10 s escribe una fila con el promedio, mínimo y máximo de A0 en ese intervalo.
# Uso:
#   powershell -ExecutionPolicy Bypass -File .\registrar_a0.ps1 -Puerto COM3 -Horas 30
# Mientras corre, ningún otro programa (monitor serial de VS Code, etc.) puede abrir el COM.

param(
    [string]$Puerto = "COM3",
    [double]$Horas = 30,
    [string]$Archivo = ("registro_a0_{0}.csv" -f (Get-Date -Format "yyyy-MM-dd_HHmm"))
)

$G = 2.983; $VOFF = 1.43          # etapa actual: V_UV = (A0 + (G-1)·V_off) / G
if (-not (Test-Path $Archivo)) {
    "fecha_hora,n,A0_prom_mV,A0_min_mV,A0_max_mV,V_UV_prom_V,nivel,saturado" | Out-File $Archivo -Encoding utf8
}
$ruta = (Resolve-Path $Archivo).Path
Write-Host "Guardando en $ruta durante $Horas h"

$fin = (Get-Date).AddHours($Horas)
$p = $null
$vals = New-Object System.Collections.Generic.List[int]; $nivel = ""
$t_fila = Get-Date
while ((Get-Date) -lt $fin) {
    try {
        if ($null -eq $p -or -not $p.IsOpen) {        # (re)abrir el puerto si se desconectó
            $p = New-Object System.IO.Ports.SerialPort $Puerto, 115200, 'None', 8, 'One'
            $p.ReadTimeout = 1000; $p.NewLine = "`n"; $p.Open(); $p.DiscardInBuffer()
        }
        $l = $p.ReadLine()
        if ($l -match 'Nivel:\s*(\S+).*A0=\s*(\d+) mV') { $nivel = $matches[1]; $vals.Add([int]$matches[2]) }
    } catch [System.TimeoutException] {
    } catch {
        if ($p) { try { $p.Close() } catch {} }; $p = $null; Start-Sleep -Seconds 5
    }
    if (((Get-Date) - $t_fila).TotalSeconds -ge 10) {
        if ($vals.Count -gt 0) {
            $m = ($vals | Measure-Object -Average -Minimum -Maximum)
            $vuv = ($m.Average / 1000 + ($G - 1) * $VOFF) / $G
            $sat = if ($m.Maximum -ge 3250) { 1 } else { 0 }
            $fila = [string]::Format([Globalization.CultureInfo]::InvariantCulture,
                "{0},{1},{2:F1},{3},{4},{5:F4},{6},{7}", (Get-Date -Format "yyyy-MM-dd HH:mm:ss"),
                $vals.Count, $m.Average, $m.Minimum, $m.Maximum, $vuv, $nivel, $sat)
            Add-Content -Path $ruta -Value $fila -Encoding utf8
        }
        $vals.Clear(); $t_fila = Get-Date
    }
}
if ($p) { $p.Close() }
Write-Host "Fin del registro: $ruta"
