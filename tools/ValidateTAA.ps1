param([switch]$SkipBuild,[ValidateRange(4,240)][int]$Frames=24)
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot
Set-Location $root
if(Get-Process -Name 'SzEngine Next' -ErrorAction SilentlyContinue){throw 'Close the editor first.'}
if(!$SkipBuild){
    & cmake --build build/vs2022 --config Release --target SzEditorApp SzTests
    if($LASTEXITCODE -ne 0){throw 'Build failed'}
    & ctest --test-dir build/vs2022 -C Release --output-on-failure
    if($LASTEXITCODE -ne 0){throw 'Tests failed'}
}
$exe=Join-Path $root 'build/vs2022/bin/Release/SzEngine Next.exe'
$project=Join-Path $root 'Projects/My Project'
$scene=Join-Path $project 'Assets/Scenes/BMW 2002 - Palm Showcase.szscene'
$report=Join-Path $root ('Reports/TAA/'+(Get-Date -Format 'yyyyMMdd-HHmmss'))
New-Item -ItemType Directory -Force $report|Out-Null
foreach($samples in 1,2,4,8){
    foreach($mode in 'no-taa','taa'){
        $name="$mode-${samples}x"
        $bmp=Join-Path $report "$name.bmp"
        $log=Join-Path $report "$name.log"
        $err=Join-Path $report "$name.stderr.log"
        $args='--project "'+$project+'" --scene "'+$scene+'" --gpu-validation --msaa '+$samples+' --'+$mode+' --render-size 1280 720 --frames '+$Frames+' --capture-viewport --capture "'+$bmp+'"'
        $p=Start-Process -FilePath $exe -WorkingDirectory $root -ArgumentList $args -RedirectStandardOutput $log -RedirectStandardError $err -Wait -PassThru
        $p.WaitForExit()
        $output=(Get-Content -LiteralPath $log -Raw)+"`n"+(Get-Content -LiteralPath $err -Raw)
        if($p.ExitCode -ne 0 -or !(Test-Path -LiteralPath $bmp) -or $output -match '(?im)\[ERROR\]|GPU device removed|\[DX12 validation\]\s+[1-9][0-9]*\s+errors?'){throw "$name failed; see $log and $err"}
        if($output -notmatch '\[DX12 validation\]\s+0\s+errors?'){throw "$name missing validation summary"}
        if($mode -eq 'taa' -and $output -notmatch "\[TAA\] Active: 1280x720, ${samples}x motion samples"){throw "$name TAA path or sample count not confirmed"}
        if($mode -eq 'no-taa' -and $output -match '\[TAA\] Active:'){throw "$name TAA unexpectedly enabled"}
        Write-Host "$name passed"
    }
}
Write-Host "Reports: $report"
