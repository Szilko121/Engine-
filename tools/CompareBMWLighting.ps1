param([switch]$SkipBuild,[ValidateSet(1,2,4,8)][int]$Samples=8)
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
function Capture([string]$name,[int]$frames,[string]$mode){
    $image=Join-Path $reports "$name.bmp"
    $log=Join-Path $reports "$name.log"
    $err=Join-Path $reports "$name.stderr.log"
    $args='--project "'+$project+'" --scene "'+$scene+'" --gpu-validation --no-vsync --msaa '+$Samples+' --atmosphere physical --tonemap agx --render-size 1920 1080 --frames '+$frames+' --capture-viewport --freeze-render-time --capture "'+$image+'" '+$mode
    $p=Start-Process -FilePath $exe -WorkingDirectory $root -ArgumentList $args -RedirectStandardOutput $log -RedirectStandardError $err -Wait -PassThru
    $p.WaitForExit()
    if($p.ExitCode -ne 0 -or !(Test-Path -LiteralPath $image) -or (Get-Item -LiteralPath $image).Length -le 54){throw "$name capture failed. See $log and $err"}
    $output=(Get-Content -LiteralPath $log -Raw)+"`n"+(Get-Content -LiteralPath $err -Raw)
    if($output -notmatch '\[DX12 validation\]\s+0\s+errors?' -or $output -match '(?im)\[ERROR\]|\[DX12 validation\]\s+[1-9][0-9]*\s+errors?'){throw "$name DX12 validation failed"}
    if($Samples -eq 8 -and $output -notmatch '\[MSAA\] Requested 8x, active 8x'){throw "$name actual 8x MSAA not confirmed"}
    Write-Host "$name passed"
    return $image
}
$before=Capture 'before' 60 '--ddgi-off --legacy-sun-projection'
$after=Capture 'after' 60 '--ddgi-off'
$beforeGI=Capture 'before-gi' 120 '--legacy-sun-projection'
$afterGI=Capture 'after-gi' 120 ''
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
        $g.DrawString('BEFORE | legacy sun projection',$font,[System.Drawing.Brushes]::White,16,6)
        $g.DrawString('AFTER | corrected sun projection',$font,[System.Drawing.Brushes]::White,($w+16),6)
        $g.DrawString($subtitle,$font,[System.Drawing.Brushes]::LightGray,16,44)
        $g.DrawImageUnscaled($a,0,90);$g.DrawImageUnscaled($b,$w,90)
        $canvas.Save((Join-Path $reports $filename),[System.Drawing.Imaging.ImageFormat]::Png)
    }finally{
        if($font){$font.Dispose()};if($g){$g.Dispose()};if($canvas){$canvas.Dispose()};$a.Dispose();$b.Dispose()
    }
}
Pair $before $after 'Before-After.png' "BMW Palm Showcase | $Samples x MSAA | DDGI off | identical frozen scene"
Pair $beforeGI $afterGI 'Before-After-RTXGI.png' "BMW Palm Showcase | $Samples x MSAA | scene DDGI | frozen animation time"
$meta=@{commit=(& git rev-parse HEAD);samples=$Samples;sceneHash=(Get-FileHash -LiteralPath $scene).Hash;comparison='same executable, only sun projection differs';repeatCapture=$repeat;before=$before;after=$after}
$meta|ConvertTo-Json|Set-Content -LiteralPath (Join-Path $reports 'comparison.json') -Encoding UTF8
Write-Host "Real viewport images: $reports"
Write-Host 'The comparison isolates this shadow fix, not all historical renderer changes. Repeated static captures are not a continuous flicker test.'
