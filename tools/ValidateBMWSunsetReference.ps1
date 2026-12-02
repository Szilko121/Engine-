param([switch]$SkipBuild,[ValidateSet(1,2,4,8)][int]$Samples=8)
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot
Set-Location $root
foreach($shader in @('Scene.hlsl','SunsetReference.hlsli','AtmosphereV2Build.hlsl')){
    $runtime=Join-Path $root "shaders/$shader"
    $editor=Join-Path $root "editor/Engine/SzRenderer/Shaders/$shader"
    if((Get-FileHash -LiteralPath $runtime).Hash -ne (Get-FileHash -LiteralPath $editor).Hash){
        throw "Shader source copies differ: $shader"
    }
}
if(Get-Process -Name 'SzEngine Next' -ErrorAction SilentlyContinue){throw 'Save and close the editor first.'}
if(!$SkipBuild){
    & cmake --build build/vs2022 --config Release --target SzEditorApp SzTests
    if($LASTEXITCODE -ne 0){throw 'Release build failed'}
    & ctest --test-dir build/vs2022 -C Release --output-on-failure
    if($LASTEXITCODE -ne 0){throw 'Unit tests failed'}
}
$exe=Join-Path $root 'build/vs2022/bin/Release/SzEngine Next.exe'
$project=Join-Path $root 'Projects/My Project'
$scene=Join-Path $project 'Assets/Scenes/BMW 2002 - Sunset Reference.szscene'
$report=Join-Path $root ('Reports/BMW-Sunset-Reference/'+(Get-Date -Format 'yyyyMMdd-HHmmss'))
New-Item -ItemType Directory -Force $report|Out-Null
foreach($mode in @('gi-on','gi-off')){
    $flag=if($mode -eq 'gi-on'){'--gi-on'}else{'--gi-off'}
    $bmp=Join-Path $report "$mode.bmp"
    $log=Join-Path $report "$mode.log"
    $err=Join-Path $report "$mode.stderr.log"
    $args='--project "'+$project+'" --scene "'+$scene+'" --gpu-validation --no-vsync --msaa '+$Samples+' --atmosphere physical --tonemap agx --taa --render-size 1920 1080 --frames 180 --capture-viewport --capture "'+$bmp+'" '+$flag
    $p=Start-Process -FilePath $exe -WorkingDirectory $root -ArgumentList $args -RedirectStandardOutput $log -RedirectStandardError $err -Wait -PassThru
    $p.WaitForExit()
    $output=(Get-Content -LiteralPath $log -Raw)+"`n"+(Get-Content -LiteralPath $err -Raw)
    if($p.ExitCode -ne 0 -or !(Test-Path -LiteralPath $bmp) -or $output -match '(?im)\[ERROR\]|GPU device removed|\[DX12 validation\]\s+[1-9][0-9]*\s+errors?'){throw "$mode failed; inspect $log and $err"}
    if($output -notmatch '\[DX12 validation\]\s+0\s+errors?' -or $output -notmatch "\[MSAA\] Requested ${Samples}x, active ${Samples}x" -or $output -notmatch '\[TAA\] Active:'){throw "$mode validation, MSAA or TAA confirmation missing"}
    Write-Host "$mode captured"
}
Write-Host "Reports: $report"
Write-Host 'Compare the live captures against the supplied reference; validation does not certify a visual match.'
