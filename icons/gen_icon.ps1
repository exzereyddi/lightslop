# LightSlop app icon generator
# Builds src\app.ico (16/24/32/48/64/128/256, 32bpp PNG frames)
# by vectorizing the "L + lightning-bolt + sparkle" tile (crisp at every size).
#
# Usage:  powershell -ExecutionPolicy Bypass -File .\gen_icon.ps1

Add-Type -AssemblyName System.Drawing
$ErrorActionPreference = 'Stop'
$here = if ($PSScriptRoot) { $PSScriptRoot } else { Split-Path -Parent $MyInvocation.MyCommand.Path }
$src = Join-Path $here 'reference.png'
$out = Join-Path $here '..\src\app.ico'
$preview = Join-Path $here 'preview.png'

# tile of the 3rd icon, top row (measured on the 1254x1254 reference sheet)
$cx = 522; $cy = 182; $cw = 211; $ch = 212

$sheet = [System.Drawing.Bitmap]::FromFile($src)
$data = $sheet.LockBits((New-Object System.Drawing.Rectangle $cx,$cy,$cw,$ch), [System.Drawing.Imaging.ImageLockMode]::ReadOnly, [System.Drawing.Imaging.PixelFormat]::Format24bppRgb)
$stride = $data.Stride
$bytes = New-Object 'byte[]' ($stride*$ch)
[System.Runtime.InteropServices.Marshal]::Copy($data.Scan0, $bytes, 0, $bytes.Length)
$sheet.UnlockBits($data); $sheet.Dispose()

# collect per-row white runs, classify into L / bolt / star
$shapes = @{ L = (New-Object System.Collections.ArrayList); B = (New-Object System.Collections.ArrayList); S = (New-Object System.Collections.ArrayList) }
for ($y = 0; $y -lt $ch; $y++) {
  $row = $y * $stride
  $x = 0
  while ($x -lt $cw) {
    $i = $row + $x*3
    $b = [int](($bytes[$i] + $bytes[$i+1] + $bytes[$i+2]) / 3)
    if ($b -gt 150) {
      $s = $x
      while ($x -lt $cw) { $i = $row + $x*3; $b2 = [int](($bytes[$i] + $bytes[$i+1] + $bytes[$i+2]) / 3); if ($b2 -le 150) { break }; $x++ }
      $e = $x - 1
      $lx = $s * 100.0 / $cw; $rx = $e * 100.0 / $cw
      if ($lx -lt 30) { [void]$shapes.L.Add(@($y, $s, $e)) }
      elseif ($lx -gt 78 -and $rx -gt 82) { [void]$shapes.S.Add(@($y, $s, $e)) }
      else { [void]$shapes.B.Add(@($y, $s, $e)) }
    } else { $x++ }
  }
}

function Build-Poly($rowsArr) {
  $arr = $rowsArr | Sort-Object { $_[0] }
  $pts = New-Object System.Collections.ArrayList
  foreach ($r in $arr) { [void]$pts.Add((New-Object System.Drawing.PointF([float]$r[2], [float]$r[0]))) }
  for ($k = $arr.Count - 1; $k -ge 0; $k--) { $r = $arr[$k]; [void]$pts.Add((New-Object System.Drawing.PointF([float]$r[1], [float]$r[0]))) }
  return , $pts.ToArray([System.Drawing.PointF])
}

function New-IconBitmap([int]$sz) {
  $s = [float]$sz
  $sx = $s / $cw; $sy = $s / $ch
  $bmp = New-Object System.Drawing.Bitmap($sz, $sz, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::AntiAlias
  $g.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
  $g.Clear([System.Drawing.Color]::Transparent)
  $rad = 0.225 * $s; $d = $rad * 2
  $tile = New-Object System.Drawing.Drawing2D.GraphicsPath
  $tile.AddArc(0.0, 0.0, $d, $d, 180, 90)
  $tile.AddArc(($s-$d), 0.0, $d, $d, 270, 90)
  $tile.AddArc(($s-$d), ($s-$d), $d, $d, 0, 90)
  $tile.AddArc(0.0, ($s-$d), $d, $d, 90, 90)
  $tile.CloseFigure()
  $black = New-Object System.Drawing.SolidBrush([System.Drawing.Color]::FromArgb(255, 11, 11, 14))
  $g.FillPath($black, $tile)
  $white = New-Object System.Drawing.SolidBrush([System.Drawing.Color]::White)
  foreach ($key in 'L','B','S') {
    $poly = Build-Poly $shapes[$key]
    if ($poly -and $poly.Length -ge 3) {
      $sp = New-Object System.Drawing.Drawing2D.GraphicsPath
      $scaled = @()
      foreach ($p in $poly) { $scaled += , (New-Object System.Drawing.PointF([float]($p.X*$sx), [float]($p.Y*$sy))) }
      $sp.AddPolygon([System.Drawing.PointF[]]$scaled)
      $g.FillPath($white, $sp)
      $sp.Dispose()
    }
  }
  $black.Dispose(); $white.Dispose(); $tile.Dispose(); $g.Dispose()
  return $bmp
}

$sizes = @(16,24,32,48,64,128,256)
$prev = New-IconBitmap 256
$prev.Save($preview, [System.Drawing.Imaging.ImageFormat]::Png)
$prev.Dispose()
$pngs = New-Object System.Collections.Generic.List[byte[]]
foreach ($sz in $sizes) { $b = New-IconBitmap $sz; $ms = New-Object System.IO.MemoryStream; $b.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png); $pngs.Add($ms.ToArray()); $ms.Dispose(); $b.Dispose() }

$fs = [System.IO.File]::Create($out)
$bw = New-Object System.IO.BinaryWriter($fs)
$bw.Write([UInt16]0); $bw.Write([UInt16]1); $bw.Write([UInt16]$sizes.Count)
$offset = 6 + 16 * $sizes.Count
for ($i = 0; $i -lt $sizes.Count; $i++) {
  $sz = $sizes[$i]; $dim = if ($sz -ge 256) { 0 } else { $sz }
  $bw.Write([Byte]$dim); $bw.Write([Byte]$dim); $bw.Write([Byte]0); $bw.Write([Byte]0)
  $bw.Write([UInt16]1); $bw.Write([UInt16]32)
  $bw.Write([UInt32]$pngs[$i].Length); $bw.Write([UInt32]$offset); $offset += $pngs[$i].Length
}
foreach ($p in $pngs) { $bw.Write($p) }
$bw.Flush(); $bw.Close(); $fs.Close()
Write-Output ("ICO written: {0} bytes" -f (Get-Item $out).Length)
