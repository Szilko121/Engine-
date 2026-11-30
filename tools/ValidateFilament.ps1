param([switch]$SkipBuild, [switch]$BenchmarkOnly, [string]$CaptureFilter='')
if($BenchmarkOnly -and $CaptureFilter){throw 'Use BenchmarkOnly or CaptureFilter, not both.'}
$script:matchedCaptures=0
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot
Set-Location $root
if(Get-Process -Name 'SzEngine Next' -ErrorAction SilentlyContinue){
 throw 'Close all SzEngine Next editor instances before validation (save your project first).'
}
New-Item -ItemType Directory -Path Reports -Force | Out-Null
# The editor shader copies must not silently diverge from the native renderer.
foreach($shader in 'Scene.hlsl','Shadow.hlsl','AtmosphereV2.hlsli','AtmosphereV2Build.hlsl','AgXToneMap.hlsli','FilamentPBR.hlsli','FilamentDFG.hlsli','SceneMaterial.hlsli','HillaireCommon.hlsli','DDGICommon.hlsli','DDGITrace.hlsl','Ocean.hlsl','SunShadow.hlsli','TAA.hlsl'){
 if ((Get-FileHash "shaders/$shader").Hash -ne (Get-FileHash "editor/Engine/SzRenderer/Shaders/$shader").Hash) {
  throw "$shader copies differ"
 }
}
$cmake=((Select-String '^CMAKE_COMMAND:INTERNAL=' build/vs2022/CMakeCache.txt).Line -split '=',2)[1]
# Windows PowerShell 5.1 can turn redirected native stderr into a
# terminating NativeCommandError even when CMake exits successfully.
# Redirect the child process streams directly and check its actual exit code.
function InvokeBuildTool([string]$exe,[string[]]$toolArgs,[string]$log,[string]$label) {
 $stdout = Join-Path $root $log
 $stderr = [IO.Path]::ChangeExtension($stdout,'stderr.log')
 Write-Host "$label ..."
 $p = Start-Process -FilePath $exe -ArgumentList $toolArgs -WorkingDirectory $root -NoNewWindow -PassThru -Wait -RedirectStandardOutput $stdout -RedirectStandardError $stderr
 $p.WaitForExit()
 $exitCode = $p.ExitCode
 if($null -eq $exitCode -or $exitCode -ne 0) {
  Get-Content -LiteralPath $stdout -Tail 40
  Get-Content -LiteralPath $stderr -Tail 40
  throw "$label failed (exit code: $exitCode). See $stdout and $stderr"
 }
 Write-Host "$label exit=0"
}
if(!$SkipBuild){
 foreach($configuration in 'Release','Debug'){
  InvokeBuildTool $cmake @('--build','build/vs2022','--config',$configuration,'--target','SzEditorApp','SzTests') "Reports/final-phase01-$configuration-build.log" "$configuration build"
  InvokeBuildTool (Join-Path (Split-Path $cmake) ctest.exe) @('--test-dir','build/vs2022','-C',$configuration,'--output-on-failure') "Reports/final-phase01-$configuration-test.log" "$configuration tests"
 }
}
$executable=Join-Path $root 'build/vs2022/bin/Release/SzEngine Next.exe'
$project=Join-Path $root 'Projects/My Project'
function AssertCapture($label,$process,$log,$errors,$capture,[bool]$validate){
 $process.WaitForExit()
 $exitCode = $process.ExitCode
 if($null -eq $exitCode){throw "$label exit code unavailable; see $log and $errors"}
 if($exitCode -ne 0){
  Get-Content -LiteralPath $log -Tail 40
  Get-Content -LiteralPath $errors -Tail 80
  throw "$label exited $exitCode; see $log and $errors"
 }
 if(!(Test-Path -LiteralPath $capture) -or (Get-Item -LiteralPath $capture).Length -le 54){throw "$label did not produce a valid-sized BMP"}
 $output = (Get-Content -LiteralPath $log -Raw) + "`n" + (Get-Content -LiteralPath $errors -Raw)
 if($output -match '(?im)\[ERROR\]|\[DX12 validation\]\s+[1-9][0-9]*\s+errors?'){throw "$label reported runtime errors; see $log and $errors"}
 if($validate -and $output -notmatch '(?im)\[DX12 validation\]\s+0\s+errors?'){throw "$label has no successful DX12 validation summary"}
}
function RunCapture($scene,$label,$extra){
 if($CaptureFilter -and $label -notlike $CaptureFilter){return}
 $script:matchedCaptures++
 $capture = "Reports/phase01-$label.bmp"
 Remove-Item -LiteralPath $capture -Force -ErrorAction SilentlyContinue
 $arguments="--project `"$project`" --scene `"$project/Assets/Scenes/$scene.szscene`" --gpu-validation --frames 4 --capture `"$root/Reports/phase01-$label.bmp`" $extra"
 $process=Start-Process -FilePath $executable -WindowStyle Hidden -ArgumentList $arguments -RedirectStandardOutput "Reports/phase01-$label.log" -RedirectStandardError "Reports/phase01-$label-errors.log" -PassThru -Wait
 AssertCapture $label $process "Reports/phase01-$label.log" "Reports/phase01-$label-errors.log" $capture $true
 if($extra -match '--atmosphere physical'){
  if((Get-Content -LiteralPath "Reports/phase01-$label.log" -Raw) -notmatch '\[Atmosphere\] Physical sky active'){
   throw "$label did not activate the physical atmosphere renderer"
  }
 }
 "$label exit=$($process.ExitCode)"
}
if(!$BenchmarkOnly){
foreach($scene in @('BMW 2002 - Palm Showcase','PBR Material Laboratory','Physical Lighting Test','Cinematic Car Test')){
 RunCapture $scene ($scene.Replace(' ','-')) ''
}
RunCapture 'BMW 2002 - Palm Showcase' 'preview' '--preview-material "Assets/Materials/BMW Palm Showcase/Ivory BMW Paint.mat"'
RunCapture 'Physical Lighting Test' 'play' '--play'
# Explicitly exercise both the spatial fallback and MSAA resolve paths.
RunCapture 'BMW 2002 - Palm Showcase' 'shadow-aa-1x' '--msaa 1 --render-size 1920 1080'
RunCapture 'BMW 2002 - Palm Showcase' 'shadow-aa-4x' '--msaa 4 --render-size 1920 1080'
RunCapture 'BMW 2002 - Palm Showcase' 'shadow-aa-8x' '--msaa 8 --render-size 1920 1080'
RunCapture 'BMW 2002 - Palm Showcase' 'lighting-water-day-8x' '--atmosphere physical --sun-elevation 55 --msaa 8 --render-size 1920 1080'
RunCapture 'BMW 2002 - Palm Showcase' 'lighting-water-sunset-8x' '--atmosphere physical --sun-elevation 5 --msaa 8 --render-size 1920 1080'
RunCapture 'BMW 2002 - Palm Showcase' 'lighting-water-night-4x' '--atmosphere physical --sun-elevation -18 --msaa 4 --render-size 1920 1080'
RunCapture 'BMW 2002 - Palm Showcase' 'renderer2-instancing-on' '--stress-objects 1000 --msaa 1 --render-size 1920 1080'
RunCapture 'BMW 2002 - Palm Showcase' 'renderer2-instancing-off' '--stress-objects 1000 --no-instancing --msaa 1 --render-size 1920 1080'
RunCapture 'BMW 2002 - Palm Showcase' 'renderer2-many-lights' '--stress-objects 1000 --stress-lights 128 --msaa 1 --render-size 1920 1080'
RunCapture 'BMW 2002 - Palm Showcase' 'renderer2-motion-1x' '--motion-debug --msaa 1 --render-size 1920 1080'
RunCapture 'BMW 2002 - Palm Showcase' 'renderer2-motion-4x' '--motion-debug --msaa 4 --render-size 1920 1080'
foreach($mode in 2..8){
 RunCapture 'PBR Material Laboratory' "renderer2-gbuffer-$mode" "--gbuffer-debug $mode --msaa 1 --render-size 1920 1080"
}
RunCapture 'PBR Material Laboratory' 'renderer2-gbuffer-roughness-4x' '--gbuffer-debug 3 --msaa 4 --render-size 1920 1080'
# Identical scene and exposure; explicit view transform only.
foreach($look in 'legacy','punchy','golden','agx'){
 RunCapture 'BMW 2002 - Palm Showcase' "tonemap-$look" "--tonemap $look --msaa 4 --render-size 1920 1080"
}
RunCapture 'PBR Material Laboratory' 'tonemap-agx-lab' '--tonemap agx --msaa 4 --render-size 1920 1080'
# Fixed camera/scene, dynamic sky and sunlight evaluated at multiple elevations.
foreach($sun in @(-12,-4,2,15,60,89)){
 RunCapture 'BMW 2002 - Palm Showcase' "atmosphere-sun-$sun" "--atmosphere physical --sun-elevation $sun --tonemap agx --msaa 4 --render-size 1920 1080"
}
RunCapture 'BMW 2002 - Palm Showcase' 'atmosphere-legacy' '--atmosphere legacy --tonemap agx --msaa 4 --render-size 1920 1080'
RunCapture 'PBR Material Laboratory' 'atmosphere-lab' '--atmosphere physical --sun-elevation 35 --tonemap agx'
RunCapture 'Physical Lighting Test' 'atmosphere-play' '--atmosphere physical --sun-elevation 35 --play'
}
if($CaptureFilter){
 if($script:matchedCaptures -eq 0){throw "No capture matched $CaptureFilter"}
 Write-Host "$script:matchedCaptures selected capture(s) completed"
 return
}
try {
foreach($mode in 'legacy','filament'){
 if($mode -eq 'legacy'){$env:SZENGINE_LEGACY_PBR='1'}else{Remove-Item Env:SZENGINE_LEGACY_PBR -ErrorAction SilentlyContinue}
 $arguments="--project `"$project`" --scene `"$project/Assets/Scenes/BMW 2002 - Palm Showcase.szscene`" --render-size 1920 1080 --atmosphere physical --tonemap agx --no-debug-layer --no-vsync --frame-stats --frames 300 --capture `"$root/Reports/ab-$mode.bmp`""
 $capture = "Reports/ab-$mode.bmp"
 Remove-Item -LiteralPath $capture -Force -ErrorAction SilentlyContinue
 $baseline=& nvidia-smi --query-gpu=memory.used --format=csv,noheader,nounits
 $process=Start-Process -FilePath $executable -WindowStyle Hidden -ArgumentList $arguments -RedirectStandardOutput "Reports/ab-$mode.log" -RedirectStandardError "Reports/ab-$mode-errors.log" -PassThru
 # Keep the native process handle open before polling HasExited. Windows
 # PowerShell can otherwise lose the exit code of Start-Process -PassThru.
 $null = $process.Handle
 $peak=0
 while(!$process.HasExited){
  $sample=& nvidia-smi --query-gpu=memory.used --format=csv,noheader,nounits
  $value=0
  if([int]::TryParse(($sample|Select-Object -First 1),[ref]$value)){$peak=[Math]::Max($peak,$value)}
  Start-Sleep -Milliseconds 250
 }
 $process.WaitForExit()
 "$mode baseline adapter MiB=$baseline peak adapter MiB=$peak" | Set-Content "Reports/ab-$mode-memory.txt"
 AssertCapture $mode $process "Reports/ab-$mode.log" "Reports/ab-$mode-errors.log" $capture $false
 "$mode exit=$($process.ExitCode)"
}
} finally {
 Remove-Item Env:SZENGINE_LEGACY_PBR -ErrorAction SilentlyContinue
}
