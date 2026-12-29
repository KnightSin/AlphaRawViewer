# Rebuild the multi-resolution native icon from the same focus reticle used by the title bar.
[CmdletBinding()]
param([string]$Output = (Join-Path $PSScriptRoot '..\src\app.ico'))
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$sizes = 16,20,24,32,40,48,64,96,128,256
$pages = [System.Collections.Generic.List[byte[]]]::new()
foreach ($size in $sizes) {
    $bitmap = [Drawing.Bitmap]::new($size, $size, [Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [Drawing.Graphics]::FromImage($bitmap)
    $g.Clear([Drawing.Color]::Transparent)
    $g.SmoothingMode = [Drawing.Drawing2D.SmoothingMode]::AntiAlias
    $g.ScaleTransform($size / 64.0, $size / 64.0)
    $shape = [Drawing.Drawing2D.GraphicsPath]::new()
    $shape.AddArc(1, 1, 25, 25, 180, 90)
    $shape.AddArc(38, 1, 25, 25, 270, 90)
    $shape.AddArc(38, 38, 25, 25, 0, 90)
    $shape.AddArc(1, 38, 25, 25, 90, 90)
    $shape.CloseFigure()
    $bg = [Drawing.Drawing2D.LinearGradientBrush]::new([Drawing.Rectangle]::new(0,0,64,64),
        [Drawing.Color]::FromArgb(35,53,81), [Drawing.Color]::FromArgb(10,16,27), 65.0)
    $g.FillPath($bg,$shape)
    $corner = [Drawing.Pen]::new([Drawing.Color]::FromArgb(99,169,255), 4.8)
    $corner.StartCap = [Drawing.Drawing2D.LineCap]::Round
    $corner.EndCap = [Drawing.Drawing2D.LineCap]::Round
    $ring = [Drawing.Pen]::new([Drawing.Color]::FromArgb(226,242,255), 4.2)
    $dot = [Drawing.SolidBrush]::new([Drawing.Color]::FromArgb(121,189,255))
    foreach ($x in -1,1) {
        foreach ($y in -1,1) {
            $g.DrawLine($corner,32+$x*8,32+$y*19,32+$x*19,32+$y*19)
            $g.DrawLine($corner,32+$x*19,32+$y*19,32+$x*19,32+$y*8)
        }
    }
    $g.DrawEllipse($ring,22,22,20,20)
    $g.FillEllipse($dot,28.5,28.5,7,7)
    $buffer = [IO.MemoryStream]::new()
    $bitmap.Save($buffer,[Drawing.Imaging.ImageFormat]::Png)
    $pages.Add($buffer.ToArray())
    foreach ($object in $buffer,$dot,$ring,$corner,$bg,$shape,$g,$bitmap) { $object.Dispose() }
}
$writer = [IO.BinaryWriter]::new([IO.File]::Create([IO.Path]::GetFullPath($Output)))
try {
    $writer.Write([uint16]0)
    $writer.Write([uint16]1)
    $writer.Write([uint16]$sizes.Length)
    $offset = 6 + 16 * $sizes.Length
    for ($i = 0; $i -lt $sizes.Length; $i++) {
        $writer.Write([byte]($sizes[$i] % 256))
        $writer.Write([byte]($sizes[$i] % 256))
        $writer.Write([uint16]0)
        $writer.Write([uint16]1)
        $writer.Write([uint16]32)
        $writer.Write([uint32]$pages[$i].Length)
        $writer.Write([uint32]$offset)
        $offset += $pages[$i].Length
    }
    foreach ($page in $pages) { $writer.Write([byte[]]$page) }
} finally { $writer.Dispose() }
