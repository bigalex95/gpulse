# Generates res/gpulse.ico: a pulse/heartbeat line in the aurora CPU gradient on a dark
# rounded square, at 16, 32, 48 (32-bit BMP entries) and 256 px (PNG entry).
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools/make_icon.ps1 [-Out res/gpulse.ico] [-Png preview.png]
#
# Windows PowerShell 5.1 (System.Drawing). -Png also writes the 256 px image as a PNG.
param(
    [string]$Out = (Join-Path $PSScriptRoot '..\res\gpulse.ico'),
    [string]$Png = ''
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

function C([string]$hex) { [System.Drawing.ColorTranslator]::FromHtml($hex) }

# Aurora theme: background and the cpu gradient stops (src/ui/theme.cpp).
$bg = C '#0a0d14'
$edge = C '#1c2232'
$stops = @((C '#2ec4b6'), (C '#90f1a0'), (C '#f9c74f'), (C '#f94160'))

# Pulse polyline in unit coordinates (flat, small bump, sharp spike, dip, flat).
$pulse = @(
    @(0.10, 0.56), @(0.30, 0.56), @(0.37, 0.44), @(0.44, 0.56), @(0.50, 0.56),
    @(0.57, 0.20), @(0.65, 0.80), @(0.71, 0.50), @(0.76, 0.56), @(0.90, 0.56))

function New-IconBitmap([int]$size) {
    $bmp = New-Object System.Drawing.Bitmap $size, $size, ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::AntiAlias
    $g.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
    $g.Clear([System.Drawing.Color]::Transparent)

    # Rounded square.
    $inset = [Math]::Max(0.5, $size / 64.0)
    $w = $size - 2 * $inset
    $r = $w * 0.22
    $path = New-Object System.Drawing.Drawing2D.GraphicsPath
    $d = 2 * $r
    $path.AddArc($inset, $inset, $d, $d, 180, 90)
    $path.AddArc($inset + $w - $d, $inset, $d, $d, 270, 90)
    $path.AddArc($inset + $w - $d, $inset + $w - $d, $d, $d, 0, 90)
    $path.AddArc($inset, $inset + $w - $d, $d, $d, 90, 90)
    $path.CloseFigure()
    $g.FillPath((New-Object System.Drawing.SolidBrush $bg), $path)
    if ($size -ge 32) {
        $g.DrawPath((New-Object System.Drawing.Pen $edge, ([float][Math]::Max(1.0, $size / 64.0))), $path)
    }

    # Pulse line: horizontal gradient through the cpu stops.
    $pts = New-Object 'System.Drawing.PointF[]' $pulse.Count
    for ($i = 0; $i -lt $pulse.Count; $i++) {
        $pts[$i] = New-Object System.Drawing.PointF ([float]($pulse[$i][0] * $size)), ([float]($pulse[$i][1] * $size))
    }
    $x0 = [float]($pulse[0][0] * $size); $x1 = [float]($pulse[-1][0] * $size)
    $width = [float][Math]::Max(1.6, $size * 0.075)
    # The gradient spans the line plus its round caps (the brush tiles outside its range).
    $brush = New-Object System.Drawing.Drawing2D.LinearGradientBrush `
        (New-Object System.Drawing.PointF ($x0 - $width), 0), (New-Object System.Drawing.PointF ($x1 + $width), 0), $stops[0], $stops[-1]
    $blend = New-Object System.Drawing.Drawing2D.ColorBlend $stops.Count
    $blend.Colors = $stops
    $blend.Positions = [float[]]@(0.0, 0.33, 0.66, 1.0)
    $brush.InterpolationColors = $blend
    $pen = New-Object System.Drawing.Pen $brush, $width
    $pen.LineJoin = [System.Drawing.Drawing2D.LineJoin]::Round
    $pen.StartCap = [System.Drawing.Drawing2D.LineCap]::Round
    $pen.EndCap = [System.Drawing.Drawing2D.LineCap]::Round
    $g.DrawLines($pen, $pts)
    $g.Dispose()
    return $bmp
}

# ICO directory entry payload: 32-bit BMP (BITMAPINFOHEADER, bottom-up BGRA, AND mask).
function Get-BmpEntry([System.Drawing.Bitmap]$bmp) {
    $s = $bmp.Width
    $ms = New-Object System.IO.MemoryStream
    $bw = New-Object System.IO.BinaryWriter $ms
    $maskStride = [int]([Math]::Ceiling($s / 32.0) * 4)
    $bw.Write([int32]40); $bw.Write([int32]$s); $bw.Write([int32]($s * 2))
    $bw.Write([int16]1); $bw.Write([int16]32); $bw.Write([int32]0)
    $bw.Write([int32]($s * $s * 4 + $maskStride * $s))
    $bw.Write([int32]0); $bw.Write([int32]0); $bw.Write([int32]0); $bw.Write([int32]0)
    $mask = New-Object byte[] ($maskStride * $s)
    for ($y = $s - 1; $y -ge 0; $y--) {
        $row = $s - 1 - $y
        for ($x = 0; $x -lt $s; $x++) {
            $c = $bmp.GetPixel($x, $y)
            $bw.Write([byte]$c.B); $bw.Write([byte]$c.G); $bw.Write([byte]$c.R); $bw.Write([byte]$c.A)
            if ($c.A -eq 0) { $mask[$row * $maskStride + [int][Math]::Floor($x / 8)] = $mask[$row * $maskStride + [int][Math]::Floor($x / 8)] -bor (0x80 -shr ($x % 8)) }
        }
    }
    $bw.Write($mask)
    $bw.Flush()
    return $ms.ToArray()
}

function Get-PngEntry([System.Drawing.Bitmap]$bmp) {
    $ms = New-Object System.IO.MemoryStream
    $bmp.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png)
    return $ms.ToArray()
}

$sizes = @(16, 32, 48, 256)
$entries = @()
foreach ($s in $sizes) {
    $bmp = New-IconBitmap $s
    if ($s -eq 256) {
        $entries += , (Get-PngEntry $bmp)
        if ($Png) { $bmp.Save($Png, [System.Drawing.Imaging.ImageFormat]::Png) }
    } else {
        $entries += , (Get-BmpEntry $bmp)
    }
    $bmp.Dispose()
}

$Out = [System.IO.Path]::GetFullPath($Out)
[System.IO.Directory]::CreateDirectory([System.IO.Path]::GetDirectoryName($Out)) | Out-Null
$fs = [System.IO.File]::Create($Out)
$w = New-Object System.IO.BinaryWriter $fs
$w.Write([int16]0); $w.Write([int16]1); $w.Write([int16]$sizes.Count)  # ICONDIR
$offset = 6 + 16 * $sizes.Count
for ($i = 0; $i -lt $sizes.Count; $i++) {                                 # ICONDIRENTRY
    $s = $sizes[$i]
    $dim = if ($s -ge 256) { 0 } else { $s }
    $w.Write([byte]$dim); $w.Write([byte]$dim); $w.Write([byte]0); $w.Write([byte]0)
    $w.Write([int16]1); $w.Write([int16]32)
    $w.Write([int32]$entries[$i].Length); $w.Write([int32]$offset)
    $offset += $entries[$i].Length
}
foreach ($e in $entries) { $w.Write([byte[]]$e) }
$w.Close()
Write-Output "wrote $Out ($offset bytes)"
