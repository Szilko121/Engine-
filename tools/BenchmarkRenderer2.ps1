param([string]$Project='', [string]$Scene='', [int[]]$StressObjects=@(1000,10000,100000), [int]$WarmupFrames=120, [int]$Samples=300, [int]$Repetitions=3, [int[]]$MSAA=@(1,4), [switch]$SkipBuild, [switch]$CompareInstancing, [int]$StressLights=0)
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot
Set-Location $root
if($WarmupFrames -lt 0 -or $Samples -lt 10 -or $Samples -gt 30000 -or $Repetitions -lt 1){throw 'Invalid benchmark settings'}
if(Get-Process -Name 'SzEngine Next' -ErrorAction SilentlyContinue){throw 'Close the editor before benchmarking.'}
if(!$Project){$Project=Join-Path $root 'Projects/My Project'}
if(!$Scene){$Scene=Join-Path $Project 'Assets/Scenes/BMW 2002 - Palm Showcase.szscene'}
$Project=(Resolve-Path $Project).Path
$Scene=(Resolve-Path $Scene).Path
$dir=Join-Path $root ('Reports/Renderer2/'+(Get-Date -Format 'yyyyMMdd-HHmmss'))
New-Item -ItemType Directory -Force -Path $dir|Out-Null
if(!$SkipBuild){
    & cmake --build build/vs2022 --config Release --target SzEditorApp SzTests
    if($LASTEXITCODE){throw 'Release build failed'}
    & ctest --test-dir build/vs2022 -C Release --output-on-failure
    if($LASTEXITCODE){throw 'Release unit tests failed'}
}
$exe=Join-Path $root 'build/vs2022/bin/Release/SzEngine Next.exe'
function Quote([string]$value){return '"'+$value+'"'}
function Run-Case([string]$label,[string]$extra,[int]$aa){
    $csv=Join-Path $dir ($label+'.csv')
    $out=Join-Path $dir ($label+'.log')
    $err=Join-Path $dir ($label+'.stderr.log')
    $arguments='--project '+(Quote $Project)+' --scene '+(Quote $Scene)+' --render-size 1920 1080 --msaa '+$aa+' --atmosphere physical --tonemap agx --no-vsync --no-debug-layer --frame-stats --warmup-frames '+$WarmupFrames+' --frames '+($WarmupFrames+$Samples+2)+' --frame-stats-file '+(Quote $csv)+' '+$extra
    Write-Host "Benchmark $label"
    $p=Start-Process -FilePath $exe -ArgumentList $arguments -WorkingDirectory $root -PassThru -NoNewWindow -RedirectStandardOutput $out -RedirectStandardError $err
    $null=$p.Handle
    $p.WaitForExit()
    if($null -eq $p.ExitCode -or $p.ExitCode -ne 0){Get-Content $err -Tail 60;throw "Benchmark $label failed, exit $($p.ExitCode)"}
    if(!(Test-Path $csv)){throw "Missing frame data for $label"}
    $rows=@(Import-Csv $csv)
    if($rows.Count -ne $Samples){throw "$label produced $($rows.Count) samples instead of $Samples"}
    $culture=[Globalization.CultureInfo]::InvariantCulture
    $frame=@($rows|ForEach-Object{[double]::Parse($_.interval_ms,$culture)}|Sort-Object)
    $gpu=@($rows|ForEach-Object{[double]::Parse($_.gpu_ms,$culture)}|Sort-Object)
    if($frame[0] -le 0 -or $gpu[-1] -le 0){throw "Invalid CPU/GPU timestamps in $label"}
    $median=$frame[[int][math]::Floor(($frame.Count-1)*0.50)]
    [pscustomobject]@{
      Case=$label; Samples=$rows.Count; MSAA=$aa
      FPS_from_median=[math]::Round(1000.0/$median,1)
      FrameP50_ms=$median; FrameP95_ms=$frame[[int][math]::Floor(($frame.Count-1)*0.95)]
      FrameP99_ms=$frame[[int][math]::Floor(($frame.Count-1)*0.99)]
      GPUP50_ms=$gpu[[int][math]::Floor(($gpu.Count-1)*0.5)]
      GPUP99_ms=$gpu[[int][math]::Floor(($gpu.Count-1)*0.99)]
      Candidates=$rows[-1].candidates; Visible=$rows[-1].visible
      Draws=$rows[-1].surface_draws; ShadowDraws=$rows[-1].shadow_draws
      ConstantBytes=$rows[-1].constant_bytes
      ActiveLights=$rows[-1].active_lights; LightReferences=$rows[-1].light_references
      LightGridFullScan=$rows[-1].light_grid_full_scan
    }
}
$results=@()
foreach($aa in $MSAA){
    if($aa -notin @(1,2,4,8)){throw "Unsupported requested MSAA $aa"}
    for($rep=1;$rep -le $Repetitions;$rep++){
        $results+=Run-Case ("bmw-{0}x-run{1}" -f $aa,$rep) '' $aa
        foreach($count in $StressObjects){
            if($count -lt 1 -or $count -gt 250000){throw "Invalid stress object count $count"}
            $results+=Run-Case ("stress-{0}-{1}x-run{2}" -f $count,$aa,$rep) "--stress-objects $count" $aa
            if($StressLights -gt 0){
                $results+=Run-Case ("lights-{0}-objects-{1}-{2}x-run{3}" -f $StressLights,$count,$aa,$rep) "--stress-objects $count --stress-lights $StressLights" $aa
            }
            if($CompareInstancing){
                $results+=Run-Case ("stress-{0}-{1}x-noinst-run{2}" -f $count,$aa,$rep) "--stress-objects $count --no-instancing" $aa
            }
        }
    }
}
$results|Export-Csv -NoTypeInformation (Join-Path $dir 'summary.csv')
$results|Format-Table -AutoSize
Write-Host "Benchmark reports: $dir"
