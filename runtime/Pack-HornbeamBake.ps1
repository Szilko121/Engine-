param([string]$Source = "$PSScriptRoot/HornbeamBaked/Hornbeam.gltf")
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$sourcePath = (Resolve-Path -LiteralPath $Source).Path
$folder = Split-Path $sourcePath
$gltf = Get-Content -LiteralPath $sourcePath -Raw | ConvertFrom-Json
$destination = Join-Path $PSScriptRoot '../assets/BMWSunset/HornbeamBaked.bgra'
$preview = Join-Path $PSScriptRoot '../Projects/My Project/Assets/ElectricDreams/Hornbeam/Textures/Baked'
New-Item -ItemType Directory -Force $preview | Out-Null
function ReadMap($map, $fallback, $name) {
    if ($null -ne $map) {
        if ($map.texCoord -and $map.texCoord -ne 0) { throw "Unsupported UV set on $name" }
        $entry = $gltf.textures[$map.index]
        $image = [Drawing.Image]::FromFile((Join-Path $folder $gltf.images[$entry.source].uri))
        try { $bitmap = [Drawing.Bitmap]::new($image,512,512) } finally { $image.Dispose() }
        $bitmap.Save((Join-Path $preview "$name.png"),[Drawing.Imaging.ImageFormat]::Png)
    } else {
        $bitmap = [Drawing.Bitmap]::new(512,512)
        $graphics = [Drawing.Graphics]::FromImage($bitmap)
        try { $graphics.Clear($fallback) } finally { $graphics.Dispose() }
    }
    try {
        $data = $bitmap.LockBits([Drawing.Rectangle]::new(0,0,512,512),[Drawing.Imaging.ImageLockMode]::ReadOnly,[Drawing.Imaging.PixelFormat]::Format32bppArgb)
        try {
            $bytes = [byte[]]::new(1048576)
            [Runtime.InteropServices.Marshal]::Copy($data.Scan0,$bytes,0,$bytes.Length)
            return ,$bytes
        } finally { $bitmap.UnlockBits($data) }
    } finally { $bitmap.Dispose() }
}
$materials = $gltf.meshes[0].primitives | ForEach-Object { $gltf.materials[$_.material] }
if (@($materials).Count -ne 4 -or @($materials | Where-Object { !$_.pbrMetallicRoughness.baseColorTexture }).Count) {
    throw 'Expected a baked base-color texture for each of the four material slots.'
}
$temp = $destination + '.tmp'
$out = [IO.File]::Create($temp)
try {
    foreach ($material in $materials) {
        $name = $material.name
        $pbr = $material.pbrMetallicRoughness
        $color = ReadMap $pbr.baseColorTexture ([Drawing.Color]::White) "$name-Albedo"
        $normal = ReadMap $material.normalTexture ([Drawing.Color]::FromArgb(128,128,255)) "$name-Normal"
        $mr = ReadMap $pbr.metallicRoughnessTexture ([Drawing.Color]::White) "$name-MetallicRoughness"
        $ao = ReadMap $material.occlusionTexture ([Drawing.Color]::White) "$name-Occlusion"
        $roughness = if ($null -ne $pbr.roughnessFactor) { $pbr.roughnessFactor } else { 1.0 }
        $metallic = if ($null -ne $pbr.metallicFactor) { $pbr.metallicFactor } else { 1.0 }
        for($i=0;$i -lt $mr.Length;$i+=4) {
            $mr[$i] = [byte]($mr[$i] * $metallic)
            $mr[$i+1] = [byte]($mr[$i+1] * $roughness)
            $mr[$i+2] = $ao[$i+2]
        }
        foreach ($bytes in @($color,$normal,$mr)) { $out.Write($bytes,0,$bytes.Length) }
    }
} finally { $out.Dispose() }
Move-Item -LiteralPath $temp -Destination $destination -Force
