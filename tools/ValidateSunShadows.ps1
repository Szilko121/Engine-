param([switch]$SkipBuild)
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot
Set-Location $root
if(Get-Process -Name 'SzEngine Next' -ErrorAction SilentlyContinue){throw 'Close the editor first.'}
if(!$SkipBuild){
    & cmake --build build/vs2022 --config Release --target SzEditorApp SzTests
    if($LASTEXITCODE -ne 0){throw 'Release build failed'}
    & ctest --test-dir build/vs2022 -C Release --output-on-failure
    if($LASTEXITCODE -ne 0){throw 'Unit tests failed'}
}
$exe=Join-Path $root 'build/vs2022/bin/Release/SzEngine Next.exe'
$project=Join-Path $root 'Projects/My Project'
$reports=Join-Path $root 'Reports/SunShadows'
New-Item -ItemType Directory -Force $reports | Out-Null
function Capture([string]$label,[int]$samples,[int]$frames,[string]$flags){
    $image=Join-Path $reports "$label.bmp"
    $log=Join-Path $reports "$label.log"
    $err=Join-Path $reports "$label.stderr.log"
    Remove-Item -LiteralPath $image -ErrorAction SilentlyContinue
    $args='--project "'+$project+'" --scene "'+$project+'/Assets/Scenes/BMW 2002 - Palm Showcase.szscene" --gpu-validation --msaa '+$samples+' --frames '+$frames+' --render-size 1280 720 --capture "'+$image+'" '+$flags
    $p=Start-Process -FilePath $exe -ArgumentList $args -WorkingDirectory $root -RedirectStandardOutput $log -RedirectStandardError $err -PassThru -Wait
    $p.WaitForExit()
    if($p.ExitCode -ne 0 -or !(Test-Path -LiteralPath $image)){throw "$label failed; inspect $log"}
    $output=(Get-Content -LiteralPath $log -Raw)+"`n"+(Get-Content -LiteralPath $err -Raw)
    if($output -notmatch '\[DX12 validation\]\s+0\s+errors?' -or $output -match '(?im)\[ERROR\]|\[DX12 validation\]\s+[1-9][0-9]*\s+errors?'){throw "$label GPU validation failed"}
    if($samples -eq 8 -and $output -notmatch '\[MSAA\] Requested 8x, active 8x'){throw "${label}: actual 8x MSAA was not confirmed"}
    Write-Host "$label passed"
}
foreach($samples in 1,2,4,8){
    Capture "csm-${samples}x-12" $samples 12 '--ddgi-off'
    Capture "csm-${samples}x-60" $samples 60 '--ddgi-off'
}
Capture 'no-sun-8x' 8 60 '--ddgi-off --no-shadows'
Capture 'csm-gi-8x' 8 60 '--ddgi-on --ddgi-debug 0'
Capture 'csm-contact-8x' 8 60 '--ddgi-off --sun-contact-shadows'
Write-Host "Compare the captures in $reports and repeat a stationary/moving camera recording. These checks do not prove temporal stability."
