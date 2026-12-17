# Barre el obturador por pasos y mide A0 en cada ángulo (con una luz UV fija sobre el sensor).
# Así se ve en qué ángulos el disco tapa el sensor sin tener que mirarlo.
# Uso: .\barrido_obturador.ps1                       (180 a 0 de 5 en 5)
#      .\barrido_obturador.ps1 -Desde 0 -Hasta 180    (en el otro sentido)
#      .\barrido_obturador.ps1 -Desde 120 -Hasta 60 -Paso 2
param([int]$Desde = 180, [int]$Hasta = 0, [int]$Paso = 5, [double]$Espera = 1.3,
      [string]$Puerto = "COM3", [string]$Archivo = "barrido_obturador.csv")
$p = New-Object System.IO.Ports.SerialPort $Puerto, 115200
try { $p.Open() } catch { Write-Host "No se pudo abrir $Puerto"; exit 1 }
Start-Sleep -Milliseconds 200
$p.Write("t 0`r")                            # texto normal (por si quedó en modo LabVIEW)
$p.Write("p $Desde`r")                       # primer ángulo: el salto puede ser grande
Start-Sleep -Milliseconds 1500
$res = @()
$dir = if ($Hasta -ge $Desde) { [math]::Abs($Paso) } else { -[math]::Abs($Paso) }
for ($a = $Desde; ($dir -gt 0 -and $a -le $Hasta) -or ($dir -lt 0 -and $a -ge $Hasta); $a += $dir) {
    $p.Write("p $a`r")
    Start-Sleep -Milliseconds 400            # que el servo llegue y el filtro RC se asiente
    $p.DiscardInBuffer()
    $fin = (Get-Date).AddSeconds($Espera); $o = ""
    while ((Get-Date) -lt $fin) { $o += $p.ReadExisting(); Start-Sleep -Milliseconds 50 }
    $mv = [regex]::Matches($o, 'Nivel:.*?A0=\s*(\d+) mV') | ForEach-Object { [int]$_.Groups[1].Value }
    $prom = if ($mv) { ($mv | Measure-Object -Average).Average } else { [double]::NaN }
    $res += [pscustomobject]@{ angulo = $a; A0_mV = [math]::Round($prom, 0); n = @($mv).Count }
    Write-Host ("{0,4}°  A0 = {1,5} mV" -f $a, [math]::Round($prom, 0))
}
$p.Write("p 40`r")                           # deja el obturador libre (40°) al terminar
$p.Close()
$res | Export-Csv $Archivo -NoTypeInformation -Encoding UTF8
$max = ($res | Measure-Object A0_mV -Maximum).Maximum
$min = ($res | Measure-Object A0_mV -Minimum).Minimum
Write-Host ""
Write-Host "A0 máximo (libre) = $max mV,  mínimo (tapado) = $min mV"
$umbral_libre = $max - 0.05 * ($max - $min)
$umbral_tapado = $min + 0.05 * ($max - $min)
Write-Host ("Ángulos con el sensor LIBRE (>95 %):  " + (($res | Where-Object { $_.A0_mV -ge $umbral_libre }).angulo -join ', '))
Write-Host ("Ángulos con el sensor TAPADO (<5 %):  " + (($res | Where-Object { $_.A0_mV -le $umbral_tapado }).angulo -join ', '))
