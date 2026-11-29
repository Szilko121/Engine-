param([switch]$SkipBuild,[switch]$Quick,[switch]$SkipBenchmark)
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot
Set-Location $root
if(Get-Process -Name 'SzEngine Next' -ErrorAction SilentlyContinue){throw 'Save and close SzEngine Next before validation.'}
$validation=@{}
if($SkipBuild){$validation.SkipBuild=$true}
& (Join-Path $PSScriptRoot 'ValidateFilament.ps1') @validation
if(!$SkipBenchmark){
    $benchmark=Join-Path $PSScriptRoot 'BenchmarkRenderer2.ps1'
    if($Quick){
        & $benchmark -SkipBuild -CompareInstancing -StressObjects @(1000,10000) -StressLights 128 -MSAA @(1) -WarmupFrames 60 -Samples 120 -Repetitions 1
    }else{
        & $benchmark -SkipBuild -CompareInstancing -StressLights 128
    }
}
Write-Host 'Validation commands completed. Inspect captures, timings and log files in Reports before accepting the branch.'
