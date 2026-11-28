param([string]$Scene = 'assets/LightingSky/scene.json', [string]$Output = 'assets/BMWSunset/MaterialAlbedo.bgra')
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$data = Get-Content -LiteralPath $Scene -Raw | ConvertFrom-Json
$out = [IO.File]::Create([IO.Path]::GetFullPath($Output))
$white = [byte[]]::new(128*128*4)
[Array]::Fill[byte]($white,255)
$converted = 0
try {
    for ($i=0; $i -lt $data.materials.Count; $i++) {
        $path = $data.materials[$i].texture
        if (!$path -or !(Test-Path -LiteralPath $path -PathType Leaf)) {
            $out.Write($white)
            continue
        }
        $original = $null
        try { $original = [Drawing.Bitmap]::new($path) }
        catch { $out.Write($white); continue }
        $small = [Drawing.Bitmap]::new(128,128,[Drawing.Imaging.PixelFormat]::Format32bppArgb)
        $graphics = [Drawing.Graphics]::FromImage($small)
        try {
            $graphics.InterpolationMode = [Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
            $graphics.CompositingMode = [Drawing.Drawing2D.CompositingMode]::SourceCopy
            $graphics.DrawImage($original,0,0,128,128)
            $bits = $small.LockBits([Drawing.Rectangle]::new(0,0,128,128),[Drawing.Imaging.ImageLockMode]::ReadOnly,[Drawing.Imaging.PixelFormat]::Format32bppArgb)
            try {
                $bytes = [byte[]]::new($white.Length)
                [Runtime.InteropServices.Marshal]::Copy($bits.Scan0,$bytes,0,$bytes.Length)
                $out.Write($bytes)
                $converted++
            } finally { $small.UnlockBits($bits) }
        } finally { $graphics.Dispose(); $small.Dispose(); $original.Dispose() }
    }
} finally { $out.Dispose() }
"Exported $converted original albedo textures into $($data.materials.Count) addressable slots."
