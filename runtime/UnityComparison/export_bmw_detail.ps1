param([string]$Scene = 'assets/LightingSky/scene.json', [string]$Output = 'assets/BMWSunset/MaterialDetail.mips')
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$materials = (Get-Content $Scene -Raw | ConvertFrom-Json).materials
$mesh = [IO.BinaryReader]::new([IO.File]::OpenRead((Resolve-Path 'assets/BMWSunset/BMW.meshpack')))
$used = @{}
try {
    $mesh.BaseStream.Position = 4
    $count = $mesh.ReadUInt32()
    $mesh.BaseStream.Position = 32
    for ($i=0; $i -lt $count; $i++) {
        $name = $mesh.ReadUInt32()
        $vertices = $mesh.ReadUInt32()
        $indices = $mesh.ReadUInt32()
        $used[$mesh.ReadUInt32()] = $true
        $mesh.BaseStream.Position += 48 + $name + 32*$vertices + 4*$indices
    }
} finally { $mesh.Dispose() }
$table = [uint32[]]::new(2*$materials.Count)
$known = @{}
$writer = [IO.BinaryWriter]::new([IO.File]::Create([IO.Path]::GetFullPath($Output)))
try {
    $writer.Write([byte[]]::new(4*$table.Length))
    for ($i=0; $i -lt $materials.Count; $i++) {
        if (!$used.ContainsKey([uint32]($i+1))) { continue }
        $path = $materials[$i].texture
        if (!$path -or !(Test-Path -LiteralPath $path)) { continue }
        if (!$known.ContainsKey($path)) {
            $image = [Drawing.Bitmap]::new($path)
            try {
                $limit = if ($materials[$i].name -match 'body_|int_detail|Tire|embl') {1024} else {512}
                $size = 1
                while (2*$size -le [Math]::Min($limit,[Math]::Max($image.Width,$image.Height))) { $size *= 2 }
                $known[$path] = @($writer.BaseStream.Position,$size)
                while ($size -ge 1) {
                    $mip = [Drawing.Bitmap]::new($size,$size,[Drawing.Imaging.PixelFormat]::Format32bppArgb)
                    $g = [Drawing.Graphics]::FromImage($mip)
                    try {
                        $g.CompositingMode = [Drawing.Drawing2D.CompositingMode]::SourceCopy
                        $g.InterpolationMode = [Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
                        $g.DrawImage($image,0,0,$size,$size)
                        $bits = $mip.LockBits([Drawing.Rectangle]::new(0,0,$size,$size),[Drawing.Imaging.ImageLockMode]::ReadOnly,$mip.PixelFormat)
                        try {
                            $bytes = [byte[]]::new(4*$size*$size)
                            [Runtime.InteropServices.Marshal]::Copy($bits.Scan0,$bytes,0,$bytes.Length)
                            $writer.Write($bytes)
                        } finally { $mip.UnlockBits($bits) }
                    } finally { $g.Dispose(); $mip.Dispose() }
                    $size = $size -shr 1
                }
            } finally { $image.Dispose() }
        }
        $table[2*$i] = $known[$path][0]
        $table[2*$i+1] = $known[$path][1]
    }
    $writer.BaseStream.Position = 0
    foreach ($entry in $table) { $writer.Write($entry) }
} finally { $writer.Dispose() }
Write-Output "$($known.Count) source maps exported"
