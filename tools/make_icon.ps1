#Requires -Version 7
# Draws the app icon (a curved white screen on a blue tile) and writes src/app.ico with
# PNG-compressed 16, 20, 24, 32, 40, 48, 64 and 256 px images.
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$root = Split-Path -Parent $PSScriptRoot
$out = Join-Path $root 'src/app.ico'

function New-IconPng([int] $s) {
    $bmp = New-Object System.Drawing.Bitmap $s, $s, ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.SmoothingMode = 'AntiAlias'
    $g.PixelOffsetMode = 'HighQuality'

    # Rounded blue tile
    $r = [Math]::Max(2.0, $s * 0.22); $d = $r * 2; $e = $s - 0.5
    $tile = New-Object System.Drawing.Drawing2D.GraphicsPath
    $tile.AddArc(0.5, 0.5, $d, $d, 180, 90)
    $tile.AddArc($e - $d, 0.5, $d, $d, 270, 90)
    $tile.AddArc($e - $d, $e - $d, $d, $d, 0, 90)
    $tile.AddArc(0.5, $e - $d, $d, $d, 90, 90)
    $tile.CloseFigure()
    $grad = New-Object System.Drawing.Drawing2D.LinearGradientBrush (New-Object System.Drawing.PointF 0, 0),
        (New-Object System.Drawing.PointF 0, $s), ([System.Drawing.Color]::FromArgb(255, 58, 120, 240)),
        ([System.Drawing.Color]::FromArgb(255, 26, 58, 150))
    $g.FillPath($grad, $tile)

    # Curved screen: top and bottom edges bow toward the middle, like a panel wrapped around you
    $l = $s * 0.15; $rt = $s * 0.85; $t = $s * 0.27; $b = $s * 0.73; $bow = $s * 0.07
    $screen = New-Object System.Drawing.Drawing2D.GraphicsPath
    $screen.AddBezier($l, $t, $s * 0.38, $t + $bow, $s * 0.62, $t + $bow, $rt, $t)
    $screen.AddLine($rt, $t, $rt, $b)
    $screen.AddBezier($rt, $b, $s * 0.62, $b - $bow, $s * 0.38, $b - $bow, $l, $b)
    $screen.CloseFigure()
    $g.FillPath([System.Drawing.Brushes]::White, $screen)

    # A taskbar strip on bigger sizes, so it reads as a desktop
    if ($s -ge 32) {
        $bar = New-Object System.Drawing.Drawing2D.GraphicsPath
        $bt = $b - $s * 0.11
        $bar.AddBezier($l, $bt, $s * 0.38, $bt - $bow, $s * 0.62, $bt - $bow, $rt, $bt)
        $bar.AddLine($rt, $bt, $rt, $b)
        $bar.AddBezier($rt, $b, $s * 0.62, $b - $bow, $s * 0.38, $b - $bow, $l, $b)
        $bar.CloseFigure()
        $barBrush = New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(255, 200, 214, 245))
        $g.FillPath($barBrush, $bar)
    }
    $g.Dispose()
    $ms = New-Object System.IO.MemoryStream
    $bmp.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png)
    $bmp.Dispose()
    return , $ms.ToArray()
}

$sizes = 16, 20, 24, 32, 40, 48, 64, 256
$images = foreach ($s in $sizes) { , (New-IconPng $s) }
$fs = [System.IO.File]::Create($out)
$w = New-Object System.IO.BinaryWriter $fs
$w.Write([uint16]0); $w.Write([uint16]1); $w.Write([uint16]$sizes.Count)
$offset = 6 + 16 * $sizes.Count
for ($i = 0; $i -lt $sizes.Count; $i++) {
    $dim = if ($sizes[$i] -ge 256) { 0 } else { $sizes[$i] }
    $w.Write([byte]$dim); $w.Write([byte]$dim); $w.Write([byte]0); $w.Write([byte]0)
    $w.Write([uint16]1); $w.Write([uint16]32)
    $w.Write([uint32]$images[$i].Length); $w.Write([uint32]$offset)
    $offset += $images[$i].Length
}
foreach ($img in $images) { $w.Write($img) }
$w.Dispose()
"Wrote $out ($((Get-Item $out).Length) bytes)"
