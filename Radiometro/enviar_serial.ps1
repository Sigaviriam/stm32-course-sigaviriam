# Manda uno o varios comandos a la Nucleo y muestra la respuesta (sin las líneas periódicas).
# Uso: .\enviar_serial.ps1 "p 45"          .\enviar_serial.ps1 "o 10","c 95" -Segundos 3
param([string[]]$Comandos = @("?"), [double]$Segundos = 2, [string]$Puerto = "COM3", [switch]$Todo)
$p = New-Object System.IO.Ports.SerialPort $Puerto, 115200
try { $p.Open() } catch { Write-Host "No se pudo abrir $Puerto (¿la Nucleo está conectada?). Puertos: $([System.IO.Ports.SerialPort]::GetPortNames() -join ', ')"; exit 1 }
Start-Sleep -Milliseconds 200
$p.DiscardInBuffer()
foreach ($c in $Comandos) { $p.Write("$c`r"); Start-Sleep -Milliseconds 150 }
$fin = (Get-Date).AddSeconds($Segundos); $o = ""
while ((Get-Date) -lt $fin) { $o += $p.ReadExisting(); Start-Sleep -Milliseconds 100 }
$p.Close()
$lineas = $o -split "`r?`n" | Where-Object { $_.Trim() }
if ($Todo) { $lineas } else {
    $lineas | Where-Object { $_ -notmatch '^\s*(Nivel:|UV:|IR:)' }
    $lineas | Where-Object { $_ -match '^Nivel:' } | Select-Object -Last 1
}
