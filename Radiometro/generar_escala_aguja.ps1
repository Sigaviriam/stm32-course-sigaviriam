param([string]$OutDir, [double]$AnchoMm = 100, [double]$AltoMm = 80)
# Escala de la aguja: A0 = z + a*IUV^b ; angulo = (A0 - 160)/(1531 - 160)*180
$z = 160.0; $a = 484.5; $b = 0.417; $a0min = 160.0; $a0max = 1531.0
$inv = [Globalization.CultureInfo]::InvariantCulture
function F($v) { $v.ToString("0.##", $inv) }
function Ang($iuv) { if ($iuv -le 0) { return 0.0 }; $a0 = $z + $a * [math]::Pow($iuv, $b); return [math]::Min(180.0, ($a0 - $a0min) / ($a0max - $a0min) * 180.0) }

function Make-Svg([bool]$espejo) {
  $cx = 90.0; $cy = 92.0
  # punto en el papel para un angulo de servo (0 = izquierda, 180 = derecha; espejo: al reves)
  $P = { param($th, $r) $t = $th * [math]::PI / 180.0; $s = if ($espejo) { 1 } else { -1 }
         @(($cx + $s * $r * [math]::Cos($t)), ($cy - $r * [math]::Sin($t))) }
  $sb = New-Object Text.StringBuilder
  [void]$sb.AppendLine('<?xml version="1.0" encoding="UTF-8"?>')
  $vbW = 176.0; $mmU = $AnchoMm / $vbW; $vbH = $AltoMm / $mmU; $vbX = 2.0; $vbY = 58.0 - $vbH / 2
  [void]$sb.AppendLine("<svg xmlns=""http://www.w3.org/2000/svg"" width=""$(F $AnchoMm)mm"" height=""$(F $AltoMm)mm"" viewBox=""$(F $vbX) $(F $vbY) $(F $vbW) $(F $vbH)"" font-family=""Arial, Helvetica, sans-serif"">")
  [void]$sb.AppendLine("<rect x=""$(F $vbX)"" y=""$(F $vbY)"" width=""$(F $vbW)"" height=""$(F $vbH)"" fill=""white""/>")
  # sectores de color (banda r 52..72)
  $sect = @(@(0, 3, '#3a9d23', 'BAJO'), @(3, 6, '#f2c500', 'MODERADO'), @(6, 11, '#f08a00', 'ALTO'), @(11, 13, '#d62828', 'EXTREMO'))
  foreach ($s in $sect) {
    $t1 = Ang $s[0]; $t2 = Ang $s[1]; $r1 = 52.0; $r2 = 72.0
    $p1 = & $P $t1 $r2; $p2 = & $P $t2 $r2; $p3 = & $P $t2 $r1; $p4 = & $P $t1 $r1
    $large = if (($t2 - $t1) -gt 180) { 1 } else { 0 }
    $sw1 = if ($espejo) { 0 } else { 1 }; $sw2 = 1 - $sw1
    $d = "M $(F $p1[0]) $(F $p1[1]) A $r2 $r2 0 $large $sw1 $(F $p2[0]) $(F $p2[1]) L $(F $p3[0]) $(F $p3[1]) A $r1 $r1 0 $large $sw2 $(F $p4[0]) $(F $p4[1]) Z"
    [void]$sb.AppendLine("<path d=""$d"" fill=""$($s[2])"" stroke=""black"" stroke-width=""0.3""/>")
    # nombre del sector en el medio de la banda
    $tm = ($t1 + $t2) / 2; $pm = & $P $tm 62.0
    $rot = if ($espejo) { 90 - $tm } else { $tm - 90 }; if (($t2 - $t1) -lt 12) { $rot = if ($espejo) { 180 - $tm } else { $tm - 180 } }
    $fs = if (($t2 - $t1) -lt 12) { 3.0 } else { 3.6 }
    $col = if ($s[3] -eq 'MODERADO') { 'black' } else { 'white' }
    [void]$sb.AppendLine("<text x=""$(F $pm[0])"" y=""$(F $pm[1])"" font-size=""$fs"" font-weight=""bold"" fill=""$col"" text-anchor=""middle"" dominant-baseline=""middle"" transform=""rotate($(F $rot) $(F $pm[0]) $(F $pm[1]))"">$($s[3])</text>")
  }
  # marcas de IUV: enteras largas con numero, medias cortas
  for ($k = 0; $k -le 24; $k++) {
    $iuv = $k / 2.0; $th = Ang $iuv; if ($th -ge 180 -and $iuv -gt 12) { continue }
    $entera = ($k % 2 -eq 0)
    $rin = if ($entera) { 72.0 } else { 72.0 }; $rout = if ($entera) { 79.0 } else { 75.5 }
    $q1 = & $P $th $rin; $q2 = & $P $th $rout
    $w = if ($entera) { 0.6 } else { 0.35 }
    [void]$sb.AppendLine("<line x1=""$(F $q1[0])"" y1=""$(F $q1[1])"" x2=""$(F $q2[0])"" y2=""$(F $q2[1])"" stroke=""black"" stroke-width=""$w""/>")
    if ($entera) {
      $qt = & $P $th 83.5
      [void]$sb.AppendLine("<text x=""$(F $qt[0])"" y=""$(F $qt[1])"" font-size=""4.2"" font-weight=""bold"" text-anchor=""middle"" dominant-baseline=""middle"">$([int]$iuv)</text>")
    }
  }
  # arco base y linea de 0-180
  $e0 = & $P 0 50; $e1 = & $P 180 50
  [void]$sb.AppendLine("<line x1=""$(F ($cx-80))"" y1=""$(F $cy)"" x2=""$(F ($cx+80))"" y2=""$(F $cy)"" stroke=""#999"" stroke-width=""0.25"" stroke-dasharray=""1.5,1""/>")
  # eje del servo
  [void]$sb.AppendLine("<circle cx=""$cx"" cy=""$cy"" r=""2.5"" fill=""none"" stroke=""black"" stroke-width=""0.4""/>")
  [void]$sb.AppendLine("<line x1=""$(F ($cx-5))"" y1=""$cy"" x2=""$(F ($cx+5))"" y2=""$cy"" stroke=""black"" stroke-width=""0.3""/><line x1=""$cx"" y1=""$(F ($cy-5))"" x2=""$cx"" y2=""$(F ($cy+5))"" stroke=""black"" stroke-width=""0.3""/>")
  [void]$sb.AppendLine("<text x=""$cx"" y=""$(F ($cy-22))"" font-size=""7"" font-weight=""bold"" text-anchor=""middle"">IUV</text>")
  [void]$sb.AppendLine("<text x=""$cx"" y=""$(F ($cy-15))"" font-size=""3.2"" text-anchor=""middle"">&#205;ndice UV</text>")
  $lado = if ($espejo) { 'derecha' } else { 'izquierda' }
  [void]$sb.AppendLine("<text x=""$cx"" y=""$(F ($cy+8))"" font-size=""4"" text-anchor=""middle"" fill=""#444"">Centro = eje del servo. Aguja en 0&#176; (oscuro) = IUV 0, a la $lado.</text>")
  [void]$sb.AppendLine("<text x=""$cx"" y=""$(F ($cy+14))"" font-size=""3.6"" text-anchor=""middle"" fill=""#444"">Curva CAMS: aguja 160 mV = 0&#176;, 1531 mV = 180&#176;. Imprimir al 100 %.</text>")
  # regla de verificacion de escala: 20 mm reales
  $L = 20.0 / $mmU; $x0 = 10.0; $yr = 112.0
  [void]$sb.AppendLine("<line x1=""$(F $x0)"" y1=""$(F $yr)"" x2=""$(F ($x0+$L))"" y2=""$(F $yr)"" stroke=""black"" stroke-width=""0.6""/><line x1=""$(F $x0)"" y1=""$(F ($yr-2))"" x2=""$(F $x0)"" y2=""$(F ($yr+2))"" stroke=""black"" stroke-width=""0.6""/><line x1=""$(F ($x0+$L))"" y1=""$(F ($yr-2))"" x2=""$(F ($x0+$L))"" y2=""$(F ($yr+2))"" stroke=""black"" stroke-width=""0.6""/>")
  [void]$sb.AppendLine("<text x=""$(F ($x0+$L+3))"" y=""$(F ($yr+1.3))"" font-size=""3.6"">&#8592; debe medir 20 mm</text>")
  [void]$sb.AppendLine('</svg>')
  return $sb.ToString()
}
$u = New-Object Text.UTF8Encoding $false
[IO.File]::WriteAllText((Join-Path $OutDir 'escala_aguja.svg'), (Make-Svg $false), $u)
[IO.File]::WriteAllText((Join-Path $OutDir 'escala_aguja_espejo.svg'), (Make-Svg $true), $u)
0..12 | ForEach-Object { "IUV {0,2} -> {1,6:0.0} grados" -f $_, (Ang $_) }
