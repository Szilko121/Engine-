param([switch]$SkipBuild,[ValidateSet(1,2,4,8)][int]$Samples=8,[ValidateRange(2,30)][int]$SequenceFrames=8)
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot
Set-Location $root
if(Get-Process -Name 'SzEngine Next' -ErrorAction SilentlyContinue){throw 'Save and close SzEngine Next first.'}
if(!$SkipBuild){
    & cmake --build build/vs2022 --config Release --target SzEditorApp SzTests
    if($LASTEXITCODE -ne 0){throw 'Build failed'}
    & ctest --test-dir build/vs2022 -C Release --output-on-failure
    if($LASTEXITCODE -ne 0){throw 'Unit tests failed'}
}
$exe=Join-Path $root 'build/vs2022/bin/Release/SzEngine Next.exe'
$project=Join-Path $root 'Projects/My Project'
$scene=Join-Path $project 'Assets/Scenes/BMW 2002 - Palm Showcase.szscene'
$stamp=Get-Date -Format 'yyyyMMdd-HHmmss'
$reports=Join-Path $root "Reports/BMW-Comparison/$stamp"
New-Item -ItemType Directory -Force $reports|Out-Null
function Capture([string]$name,[int]$frames,[string]$mode,[int]$sequence=0){
    $image=Join-Path $reports "$name.bmp"
    $log=Join-Path $reports "$name.log"
    $err=Join-Path $reports "$name.stderr.log"
    $args='--project "'+$project+'" --scene "'+$scene+'" --gpu-validation --no-vsync --msaa '+$Samples+' --atmosphere physical --tonemap agx --render-size 1920 1080 --frames '+$frames+' --capture-viewport --freeze-render-time --capture "'+$image+'" '+$mode
    if($sequence -gt 0){$args+=' --capture-sequence '+$sequence}
    $p=Start-Process -FilePath $exe -WorkingDirectory $root -ArgumentList $args -RedirectStandardOutput $log -RedirectStandardError $err -Wait -PassThru
    $p.WaitForExit()
    if($p.ExitCode -ne 0 -or !(Test-Path -LiteralPath $image) -or (Get-Item -LiteralPath $image).Length -le 54){throw "$name capture failed. See $log and $err"}
    $output=(Get-Content -LiteralPath $log -Raw)+"`n"+(Get-Content -LiteralPath $err -Raw)
    if($output -notmatch '\[DX12 validation\]\s+0\s+errors?' -or $output -match '(?im)\[ERROR\]|\[DX12 validation\]\s+[1-9][0-9]*\s+errors?'){throw "$name DX12 validation failed"}
    if($Samples -eq 8 -and $output -notmatch '\[MSAA\] Requested 8x, active 8x'){throw "$name actual 8x MSAA not confirmed"}
    Write-Host "$name passed"
    return $image
}
$before=Capture 'before' 60 '--ddgi-off --legacy-sun-projection' $SequenceFrames
$after=Capture 'after' 60 '--ddgi-off' $SequenceFrames
$beforeGI=Capture 'before-gi' 120 '--legacy-sun-projection' $SequenceFrames
$afterGI=Capture 'after-gi' 120 '' $SequenceFrames
$repeat=Capture 'after-repeat' 60 '--ddgi-off'
Add-Type -AssemblyName System.Drawing
function Pair([string]$left,[string]$right,[string]$filename,[string]$subtitle){
    $a=New-Object System.Drawing.Bitmap($left)
    $b=New-Object System.Drawing.Bitmap($right)
    $canvas=$null;$g=$null;$font=$null
    try{
        if($a.Width -ne $b.Width -or $a.Height -ne $b.Height){throw 'Comparison image sizes differ'}
        $w=$a.Width;$h=$a.Height
        $canvas=New-Object System.Drawing.Bitmap(($w*2),($h+90))
        $g=[System.Drawing.Graphics]::FromImage($canvas)
        $g.Clear([System.Drawing.Color]::FromArgb(20,23,29))
        $font=New-Object System.Drawing.Font('Segoe UI',20)
        $g.DrawString('BEFORE | reversed sun projection',$font,[System.Drawing.Brushes]::White,16,6)
        $g.DrawString('AFTER | incoming sun projection',$font,[System.Drawing.Brushes]::White,($w+16),6)
        $g.DrawString($subtitle,$font,[System.Drawing.Brushes]::LightGray,16,44)
        $g.DrawImageUnscaled($a,0,90);$g.DrawImageUnscaled($b,$w,90)
        $canvas.Save((Join-Path $reports $filename),[System.Drawing.Imaging.ImageFormat]::Png)
    }finally{
        if($font){$font.Dispose()};if($g){$g.Dispose()};if($canvas){$canvas.Dispose()};$a.Dispose();$b.Dispose()
    }
}
Pair $before $after 'Before-After.png' "BMW Palm Showcase | $Samples x MSAA | DDGI off | identical frozen scene"
Pair $beforeGI $afterGI 'Before-After-RTXGI.png' "BMW Palm Showcase | $Samples x MSAA | scene DDGI | frozen animation time"
function SequenceMetric([string]$name,[string]$last,[int]$totalFrames){
    $files=@()
    for($i=$totalFrames-$SequenceFrames+1;$i -lt $totalFrames;$i++){
        $file=Join-Path $reports "$name-frame-$i.bmp"
        if(!(Test-Path -LiteralPath $file)){throw "Missing sequence frame: $file"}
        $files+=$file
    }
    $files+=$last
    $sum=0.0;$max=0.0;$pairs=0
    for($i=1;$i -lt $files.Count;$i++){
        $a=New-Object System.Drawing.Bitmap($files[$i-1])
        $b=New-Object System.Drawing.Bitmap($files[$i])
        try{
            if($a.Width -ne $b.Width -or $a.Height -ne $b.Height){throw 'Sequence size mismatch'}
            $difference=0.0;$count=0
            for($y=0;$y -lt $a.Height;$y+=8){for($x=0;$x -lt $a.Width;$x+=8){
                $p=$a.GetPixel($x,$y);$q=$b.GetPixel($x,$y)
                $difference+=([Math]::Abs([int]$p.R-[int]$q.R)+[Math]::Abs([int]$p.G-[int]$q.G)+[Math]::Abs([int]$p.B-[int]$q.B))/3.0
                $count++
            }}
            $mean=$difference/[Math]::Max(1,$count);$sum+=$mean;$max=[Math]::Max($max,$mean);$pairs++
        }finally{$a.Dispose();$b.Dispose()}
    }
    return [PSCustomObject]@{mode=$name;frames=$files.Count;meanRGBChange=$sum/[Math]::Max(1,$pairs);maxPairRGBChange=$max}
}
$metrics=@(
    (SequenceMetric 'before' $before 60)
    (SequenceMetric 'after' $after 60)
    (SequenceMetric 'before-gi' $beforeGI 120)
    (SequenceMetric 'after-gi' $afterGI 120)
)
$metrics|Export-Csv -NoTypeInformation -Encoding UTF8 (Join-Path $reports 'Temporal-Stability.csv')
$metrics|Format-Table -AutoSize
$meta=@{commit=(& git rev-parse HEAD);samples=$Samples;sceneHash=(Get-FileHash -LiteralPath $scene).Hash;comparison='same executable, only sun projection differs';repeatCapture=$repeat;before=$before;after=$after}
$meta|ConvertTo-Json|Set-Content -LiteralPath (Join-Path $reports 'comparison.json') -Encoding UTF8
Write-Host "Real viewport images: $reports"
Write-Host 'The comparison isolates this shadow fix, not all historical renderer changes. Consecutive-frame RGB metrics isolate static-camera, frozen-animation flicker; they do not measure motion-camera stability or GPU performance.'
