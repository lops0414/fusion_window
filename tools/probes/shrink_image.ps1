param(
    [Parameter(Mandatory=$true)][string]$In,
    [Parameter(Mandatory=$true)][string]$Out,
    [int]$Div = 3
)
# 缩小 bmp -> png，方便人工/多模态查看。ASCII-only.
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$src = [System.Drawing.Bitmap]::FromFile($In)
Write-Host ("in={0}x{1}" -f $src.Width, $src.Height)
$w = [int]($src.Width / $Div)
$h = [int]($src.Height / $Div)
$dst = New-Object System.Drawing.Bitmap $w, $h
$g = [System.Drawing.Graphics]::FromImage($dst)
$g.InterpolationMode = 'HighQualityBicubic'
$g.DrawImage($src, 0, 0, $w, $h)
$dst.Save($Out, [System.Drawing.Imaging.ImageFormat]::Png)
$g.Dispose(); $dst.Dispose(); $src.Dispose()
Write-Host ("out={0}x{1} -> {2}" -f $w, $h, $Out)
