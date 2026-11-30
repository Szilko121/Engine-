param([switch]$SkipBuild,[ValidateSet(1,2,4,8)][int]$Samples=8)
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot
Set-Location $root
if(Get-Process -Name 'SzEngine Next' -ErrorAction SilentlyContinue){throw 'Save and close the editor first.'}
if(!$SkipBuild){
    & cmake --build build/vs2022 --config Release --target SzEditorApp SzTests
    if($LASTEXITCODE -ne 0){throw 'Build failed'}
}
& ctest --test-dir build/vs2022 -C Release --output-on-failure
if($LASTEXITCODE -ne 0){throw 'Tests failed'}
$exe=Join-Path $root 'build/vs2022/bin/Release/SzEngine Next.exe'
$project=Join-Path $root 'Projects/My Project'
$scene=Join-Path $project 'Assets/Scenes/BMW Daylight.szscene'
$report=Join-Path $root ('Reports/Automotive-Paint/'+(Get-Date -Format 'yyyyMMdd-HHmmss'))
New-Item -ItemType Directory -Force $report|Out-Null
foreach($sky in @('legacy','physical')){
    foreach($angle in @('full','closeup')){
        $name="$sky-$angle"
        $bmp=Join-Path $report "$name.bmp"
        $log=Join-Path $report "$name.log"
        $err=Join-Path $report "$name.stderr.log"
        $args='--project "'+$project+'" --scene "'+$scene+'" --gpu-validation --no-vsync --msaa '+$Samples+' --atmosphere '+$sky+' --tonemap agx --taa --ddgi-on --render-size 1920 1080 --frames 180 --capture-viewport --capture "'+$bmp+'"'
        if($angle -eq 'closeup'){$args+=' --paint-closeup'}
        $p=Start-Process -FilePath $exe -WorkingDirectory $root -ArgumentList $args -RedirectStandardOutput $log -RedirectStandardError $err -Wait -PassThru
        $p.WaitForExit()
        $output=(Get-Content -LiteralPath $log -Raw)+"`n"+(Get-Content -LiteralPath $err -Raw)
        if($p.ExitCode -ne 0 -or !(Test-Path -LiteralPath $bmp) -or $output -match '(?im)\[ERROR\]|GPU device removed|\[DX12 validation\]\s+[1-9][0-9]*\s+errors?'){throw "$name failed; inspect $log and $err"}
        if($output -notmatch '\[DX12 validation\]\s+0\s+errors?' -or $output -notmatch "\[MSAA\] Requested ${Samples}x, active ${Samples}x" -or $output -notmatch '\[TAA\] Active:'){throw "$name validation, MSAA or TAA confirmation missing"}
        if($angle -eq 'closeup' -and $output -notmatch 'BMW paint close-up diagnostic camera active'){throw "$name close-up camera not confirmed"}
        Write-Host "$name captured"
    }
}
Write-Host "Reports: $report"
Write-Host 'Compare full-car and close-up captures visually; no photorealism certification is implied.'
