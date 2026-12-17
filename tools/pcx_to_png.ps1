param(
    [Parameter(Mandatory=$true)][string]$Pcx,
    [Parameter(Mandatory=$true)][string]$Png,
    [int]$Scale = 1
)
# Converts an 8-bit RLE PCX written by the 1998 GAMECOM.EXE to a PNG for looking at it.
Add-Type -AssemblyName System.Drawing
$d = [IO.File]::ReadAllBytes((Resolve-Path $Pcx).Path)
if ($d.Length -lt 897 -or $d[0] -ne 10 -or $d[2] -ne 1) { throw "Not an 8-bit RLE PCX: $Pcx" }
$bps = [BitConverter]::ToUInt16($d, 66)
$w = [BitConverter]::ToUInt16($d, 8) - [BitConverter]::ToUInt16($d, 4) + 1
$h = [BitConverter]::ToUInt16($d, 10) - [BitConverter]::ToUInt16($d, 6) + 1
$bmp = New-Object System.Drawing.Bitmap -ArgumentList $w, $h
$pos = 128
for ($y = 0; $y -lt $h; $y++) {
    $row = New-Object byte[] $bps
    $x = 0
    while ($x -lt $bps) {
        $v = $d[$pos++]; $count = 1
        if (($v -band 0xC0) -eq 0xC0) { $count = $v -band 0x3F; $v = $d[$pos++] }
        for ($i = 0; $i -lt $count -and $x -lt $bps; $i++) { $row[$x++] = $v }
    }
    for ($x = 0; $x -lt $w; $x++) {
        $o = $d.Length - 768 + 3 * $row[$x]
        $bmp.SetPixel($x, $y, [System.Drawing.Color]::FromArgb($d[$o], $d[$o + 1], $d[$o + 2]))
    }
}
if ($Scale -gt 1) {
    $big = New-Object System.Drawing.Bitmap -ArgumentList ($w * $Scale), ($h * $Scale)
    $g = [System.Drawing.Graphics]::FromImage($big)
    $g.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::NearestNeighbor
    $g.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::Half
    $g.DrawImage($bmp, 0, 0, $w * $Scale, $h * $Scale)
    $bmp = $big
}
$target = if ([IO.Path]::IsPathRooted($Png)) { $Png } else { Join-Path (Get-Location).Path $Png }
$bmp.Save($target, [System.Drawing.Imaging.ImageFormat]::Png)

