param([switch]$SkipBuild)
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot
Set-Location $root
$cmake=((Select-String '^CMAKE_COMMAND:INTERNAL=' build/vs2022/CMakeCache.txt).Line -split '=',2)[1]
if(!$SkipBuild){
 foreach($configuration in 'Release','Debug'){
  & $cmake --build build/vs2022 --config $configuration --target SzEditorApp SzTests *> "Reports/final-phase01-$configuration-build.log"
  if($LASTEXITCODE){throw "Build failed for $configuration"}
  & (Join-Path (Split-Path $cmake) ctest.exe) --test-dir build/vs2022 -C $configuration --output-on-failure *> "Reports/final-phase01-$configuration-test.log"
  if($LASTEXITCODE){throw "Tests failed for $configuration"}
 }
}
$executable=Join-Path $root 'build/vs2022/bin/Release/SzEngine Next.exe'
$project=Join-Path $root 'Projects/My Project'
function RunCapture($scene,$label,$extra){
 $arguments="--project `"$project`" --scene `"$project/Assets/Scenes/$scene.szscene`" --gpu-validation --frames 4 --capture `"$root/Reports/phase01-$label.bmp`" $extra"
 $process=Start-Process -FilePath $executable -WindowStyle Hidden -ArgumentList $arguments -RedirectStandardOutput "Reports/phase01-$label.log" -RedirectStandardError "Reports/phase01-$label-errors.log" -PassThru -Wait
 "$label exit=$($process.ExitCode)"
}
foreach($scene in @('BMW 2002 - Palm Showcase','PBR Material Laboratory','Physical Lighting Test','Cinematic Car Test')){
 RunCapture $scene ($scene.Replace(' ','-')) ''
}
RunCapture 'BMW 2002 - Palm Showcase' 'preview' '--preview-material "Assets/Materials/BMW Palm Showcase/Ivory BMW Paint.mat"'
RunCapture 'Physical Lighting Test' 'play' '--play'
foreach($mode in 'legacy','filament'){
 if($mode -eq 'legacy'){$env:SZENGINE_LEGACY_PBR='1'}else{Remove-Item Env:SZENGINE_LEGACY_PBR -ErrorAction SilentlyContinue}
 $arguments="--project `"$project`" --scene `"$project/Assets/Scenes/BMW 2002 - Palm Showcase.szscene`" --render-size 1920 1080 --no-debug-layer --no-vsync --frame-stats --frames 300 --capture `"$root/Reports/ab-$mode.bmp`""
 $baseline=& nvidia-smi --query-gpu=memory.used --format=csv,noheader,nounits
 $process=Start-Process -FilePath $executable -WindowStyle Hidden -ArgumentList $arguments -RedirectStandardOutput "Reports/ab-$mode.log" -RedirectStandardError "Reports/ab-$mode-errors.log" -PassThru
 $peak=0
 while(!$process.HasExited){
  $sample=& nvidia-smi --query-gpu=memory.used --format=csv,noheader,nounits
  $value=0
  if([int]::TryParse(($sample|Select-Object -First 1),[ref]$value)){$peak=[Math]::Max($peak,$value)}
  Start-Sleep -Milliseconds 250
 }
 "$mode baseline adapter MiB=$baseline peak adapter MiB=$peak" | Set-Content "Reports/ab-$mode-memory.txt"
 "$mode exit=$($process.ExitCode)"
}
Remove-Item Env:SZENGINE_LEGACY_PBR -ErrorAction SilentlyContinue
