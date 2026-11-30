param([switch]$SkipBuild,[ValidateSet(1,2,4,8)][int]$Samples=4)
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
$report=Join-Path $root ('Reports/Coastal-Look/'+(Get-Date -Format 'yyyyMMdd-HHmmss'))
New-Item -ItemType Directory -Force $report|Out-Null
function Capture([string]$name,[string]$mode){
    $bmp=Join-Path $report "$name.bmp";$log=Join-Path $report "$name.log";$err=Join-Path $report "$name.stderr.log"
    $args='--project "'+$project+'" --scene "'+$scene+'" --gpu-validation --msaa '+$Samples+' --atmosphere physical --tonemap agx --taa --render-size 1920 1080 --frames 120 --freeze-render-time --capture-viewport --capture "'+$bmp+'" '+$mode
    $p=Start-Process -FilePath $exe -WorkingDirectory $root -ArgumentList $args -RedirectStandardOutput $log -RedirectStandardError $err -Wait -PassThru
    $p.WaitForExit()
    $output=(Get-Content -LiteralPath $log -Raw)+"`n"+(Get-Content -LiteralPath $err -Raw)
    if($p.ExitCode -ne 0 -or !(Test-Path -LiteralPath $bmp) -or $output -match '(?im)\[ERROR\]|GPU device removed|\[DX12 validation\]\s+[1-9][0-9]*\s+errors?'){throw "$name failed; see $log and $err"}
    if($output -notmatch '\[DX12 validation\]\s+0\s+errors?' -or $output -notmatch "\[TAA\] Active: 1920x1080, ${Samples}x motion samples" -or $output -notmatch '\[Atmosphere\] Physical sky active'){throw "$name required path not confirmed"}
    Write-Host "$name passed"
    return $bmp
}
$after=Capture 'after-rain' ''
$noGI=Capture 'after-rain-no-gi' '--ddgi-off'
$day=Capture 'daylight' '--sun-elevation 45'
Add-Type -AssemblyName System.Drawing
foreach($file in $after,$noGI,$day){
    $image=New-Object System.Drawing.Bitmap($file)
    try{$image.Save([IO.Path]::ChangeExtension($file,'png'),[System.Drawing.Imaging.ImageFormat]::Png)}finally{$image.Dispose()}
}
# Historical baseline is real output, but has different scene framing, lighting
# and AA. The overall look comparison must not be interpreted as a controlled
# renderer benchmark. CompareBMWLighting.ps1 is the isolated shadow A/B.
$before=Join-Path $root 'Reports/BMW-Comparison/20261130-151425/after-gi.bmp'
if(Test-Path -LiteralPath $before){
    $a=New-Object System.Drawing.Bitmap($before);$b=New-Object System.Drawing.Bitmap($after)
    $canvas=$null;$g=$null;$font=$null
    try{
        $w=$b.Width;$h=$b.Height
        $canvas=New-Object System.Drawing.Bitmap(($w*2),($h+80))
        $g=[System.Drawing.Graphics]::FromImage($canvas)
        $g.Clear([System.Drawing.Color]::FromArgb(20,23,29))
        $font=New-Object System.Drawing.Font('Segoe UI',20)
        $g.DrawString('BEFORE | 9a8b11c historical capture',$font,[System.Drawing.Brushes]::White,16,6)
        $g.DrawString('AFTER | current physical after-rain scene',$font,[System.Drawing.Brushes]::White,($w+16),6)
        $g.DrawString('Different framing and AA: overall look comparison, not isolated benchmark',$font,[System.Drawing.Brushes]::LightGray,16,40)
        $g.DrawImage($a,0,80,$w,$h);$g.DrawImageUnscaled($b,$w,80)
        $canvas.Save((Join-Path $report 'Before-After-Look.png'),[System.Drawing.Imaging.ImageFormat]::Png)
    }finally{if($font){$font.Dispose()};if($g){$g.Dispose()};if($canvas){$canvas.Dispose()};$a.Dispose();$b.Dispose()}
}
Write-Host "Actual GPU captures: $report"
