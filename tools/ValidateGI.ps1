param([switch]$SkipBuild,[switch]$CoastalOnly)
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot
Set-Location $root
if(Get-Process -Name 'SzEngine Next' -ErrorAction SilentlyContinue){throw 'Save and close SzEngine Next first.'}
if(!$SkipBuild){
    foreach($config in 'Release','Debug'){
        & cmake --build build/vs2022 --config $config --target SzEditorApp SzTests
        if($LASTEXITCODE -ne 0){throw "$config build failed"}
        & ctest --test-dir build/vs2022 -C $config --output-on-failure
        if($LASTEXITCODE -ne 0){throw "$config tests failed"}
    }
}
$exe=Join-Path $root 'build/vs2022/bin/Release/SzEngine Next.exe'
$project=Join-Path $root 'Projects/My Project'
$reports=Join-Path $root 'Reports/GI'
New-Item -ItemType Directory -Force $reports | Out-Null
function Capture([string]$scene,[string]$label,[string]$options,[int]$expectedRays,[int]$samples=1,[int]$frames=180){
    $image=Join-Path $reports "$label.bmp"
    $log=Join-Path $reports "$label.log"
    $err=Join-Path $reports "$label.stderr.log"
    Remove-Item -LiteralPath $image -ErrorAction SilentlyContinue
    $args='--project "'+$project+'" --scene "'+$project+'/Assets/Scenes/'+$scene+'.szscene" --gpu-validation --capture-viewport --freeze-render-time --msaa '+$samples+' --frames '+$frames+' --capture "'+$image+'" '+$options
    $p=Start-Process -FilePath $exe -ArgumentList $args -WorkingDirectory $root -RedirectStandardOutput $log -RedirectStandardError $err -PassThru -Wait
    $p.WaitForExit()
    if($p.ExitCode -ne 0){throw "$label failed: $($p.ExitCode). See $log and $err"}
    if(!(Test-Path -LiteralPath $image) -or (Get-Item -LiteralPath $image).Length -le 54){throw "$label missing capture"}
    $output=(Get-Content -LiteralPath $log -Raw)+"`n"+(Get-Content -LiteralPath $err -Raw)
    if($output -notmatch '\[DX12 validation\]\s+0\s+errors?' -or $output -match '(?im)\[ERROR\]|\[DX12 validation\]\s+[1-9][0-9]*\s+errors?'){throw "$label GPU validation failed"}
    if($expectedRays -gt 0 -and $output -notmatch '\[Local GI\] 2048 ray-traced probes initialized'){throw "$label local GI volume did not initialize"}
    if($expectedRays -eq 0 -and $output -match '\[Local GI\] 2048 ray-traced probes initialized'){throw "$label GI initialized despite disabled override"}
    if($expectedRays -gt 0 -and $label -notlike 'debug-*' -and $output -notmatch '\[GI\] Screen-space gather pipeline ready \(half-resolution trace \+ bilateral resolve\)'){throw "$label screen GI pipeline did not initialize"}
    Write-Host "$label passed"
}
if(!$CoastalOnly){
$bounce='RTXGI DDGI Color Bounce'
Capture $bounce 'bounce-off' '--gi-off' 0
foreach($rays in 64,128,256,512){Capture $bounce "bounce-$rays" "--gi-on --gi-rays $rays" $rays}
foreach($mode in 1..4){Capture $bounce "debug-$mode" "--gi-on --gi-debug $mode" 128}
}
foreach($samples in 1,2,4,8){
    foreach($frames in 12,60){
        Capture 'BMW 2002 - Palm Showcase' "bmw-off-$($samples)x-$frames" '--gi-off' 0 $samples $frames
        Capture 'BMW 2002 - Palm Showcase' "bmw-on-$($samples)x-$frames" '--gi-on --gi-debug 0' 128 $samples $frames
    }
}
Write-Host "GI captures completed. Inspect ON/OFF and debug images in $reports; zero DX12 errors alone does not establish image correctness."

# Guard against the original neon probe-state regression in the Lit BMW view.
Add-Type -AssemblyName System.Drawing
function NeonFraction([string]$path){
    $bitmap=New-Object System.Drawing.Bitmap($path)
    try{
        $neon=0;$count=0
        for($y=0;$y -lt $bitmap.Height;$y+=8){for($x=0;$x -lt $bitmap.Width;$x+=8){
            $c=$bitmap.GetPixel($x,$y);$count++
            if($c.G -gt 150 -and $c.G -gt ($c.R+65) -and $c.G -gt ($c.B+65)){$neon++}
        }}
        return $neon/[Math]::Max(1,$count)
    }finally{$bitmap.Dispose()}
}
foreach($samples in 1,2,4,8){foreach($frames in 12,60){
    $off=NeonFraction (Join-Path $reports "bmw-off-$($samples)x-$frames.bmp")
    $on=NeonFraction (Join-Path $reports "bmw-on-$($samples)x-$frames.bmp")
    if($on -gt ($off+.05)){throw "Unexpected neon-green diagnostic colors in Lit BMW ($samples x MSAA, $frames frames): $on vs $off"}
}}
Write-Host 'Lit diagnostic-color guard passed (heuristic; visual review still required).'
if(!$CoastalOnly){
    # A passing validation layer does not prove that bounced illumination is
    # actually visible. Compare matching GI-on/off viewport captures.
    $offImg=New-Object System.Drawing.Bitmap((Join-Path $reports 'bounce-off.bmp'))
    $onImg=New-Object System.Drawing.Bitmap((Join-Path $reports 'bounce-128.bmp'))
    try{
        if($offImg.Width -ne $onImg.Width -or $offImg.Height -ne $onImg.Height){throw 'Bounce capture size mismatch'}
        $changed=0;$count=0;$difference=0.0
        for($y=0;$y -lt $offImg.Height;$y+=4){for($x=0;$x -lt $offImg.Width;$x+=4){
            $a=$offImg.GetPixel($x,$y);$b=$onImg.GetPixel($x,$y)
            $dr=[Math]::Abs([int]$a.R-[int]$b.R);$dg=[Math]::Abs([int]$a.G-[int]$b.G);$db=[Math]::Abs([int]$a.B-[int]$b.B)
            $difference+=($dr+$dg+$db)/3.0
            if([Math]::Max($dr,[Math]::Max($dg,$db)) -gt 3){$changed++}
            $count++
        }}
        $mean=$difference/[Math]::Max(1,$count)
        $fraction=$changed/[Math]::Max(1,$count)
        $stats=[pscustomobject]@{meanRgbDifference=$mean;changedPixelFraction=$fraction;width=$offImg.Width;height=$offImg.Height}
        $stats|ConvertTo-Json|Set-Content -Encoding UTF8 (Join-Path $reports 'bounce-comparison.json')
        if($fraction -lt .001){throw 'GI-on/off Cornell captures are effectively identical; investigate the GI contribution'}
        Write-Host "Bounce difference: $mean / 255 mean; changed fraction $fraction"
    }finally{$offImg.Dispose();$onImg.Dispose()}
}
