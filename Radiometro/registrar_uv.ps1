# Registra la señal UV del radiómetro con la hora del PC, para compararla con el SIATA.
# Uso (en PowerShell, con el firmware prueba_nivel_uv cargado y nada más usando el COM):
#   powershell -ExecutionPolicy Bypass -File .\registrar_uv.ps1 -Puerto COM3
# Detener con Ctrl+C. Cada 10 s agrega una fila al CSV:
#   fecha_hora, t_ms, n, A0_mV, desv_mV, VDDA_mV, nivel, sat
# (A0_mV es el promedio de ~40 lecturas corregido con la VDDA real; sat > 0 = cerca de saturar)

param(
    [string]$Puerto = "COM3",
    [string]$Archivo = ("registro_uv_{0}.csv" -f (Get-Date -Format "yyyy-MM-dd_HHmm"))
)

$p = New-Object System.IO.Ports.SerialPort $Puerto, 115200, 'None', 8, 'One'
$p.NewLine = "`n"
$p.ReadTimeout = 1000
$p.Open()
$p.DiscardInBuffer()

if (-not (Test-Path $Archivo)) {
    "fecha_hora,t_ms,n,A0_mV,desv_mV,VDDA_mV,nivel,sat" | Out-File -FilePath $Archivo -Encoding utf8
}
$ruta = (Resolve-Path $Archivo).Path
Write-Host "Guardando en $ruta  (Ctrl+C para terminar)"

# El comando 'r' alterna el registro: se envía y se confirma con la respuesta del firmware.
$p.Write("r`r")
$activo = $false

try {
    while ($true) {
        try { $linea = $p.ReadLine().Trim() } catch [System.TimeoutException] { continue }
        if ($linea -eq "Registro UV: OFF") { $p.Write("r`r"); continue }   # estaba prendido: volver a ON
        if ($linea -eq "Registro UV: ON (una linea UV,... cada 10 s)") { $activo = $true; Write-Host "Registro activo"; continue }
        if ($linea.StartsWith("UV,")) {
            $fila = (Get-Date -Format "yyyy-MM-dd HH:mm:ss") + "," + $linea.Substring(3)
            Add-Content -Path $ruta -Value $fila -Encoding utf8
            Write-Host $fila
        }
    }
}
finally {
    if ($activo -and $p.IsOpen) { $p.Write("r`r") }   # apaga el registro en la placa
    $p.Close()
    Write-Host "Puerto cerrado. Datos en $ruta"
}
