param(
    [Parameter(Mandatory)][string]$BuildRoot,
    [Parameter(Mandatory)][string]$HostExe,
    [string]$StageName = 'Stage'
)
$ErrorActionPreference = 'Stop'
$hostBinary = (Resolve-Path -LiteralPath $HostExe).Path
$project = Join-Path $BuildRoot 'MyEngineRender/MyEngineRender.uproject'
$engine = Join-Path $BuildRoot 'UnrealEngine/Engine'
$cook = Join-Path $BuildRoot 'ContentPrep/MyEngineRender/Saved/Cooked/Windows'
$stage = Join-Path $BuildRoot $StageName
Set-Item Env:UE-ZenDataPath (Join-Path $BuildRoot 'Zen')
& "$engine/Build/BatchFiles/RunUAT.bat" BuildCookRun "-project=$project" -platform=Win64 -clientconfig=Development -skipbuild -skipcook "-cookoutputdir=$cook" -stage -pak -iostore "-stagingdirectory=$stage" -nop4 -unattended
if ($LASTEXITCODE -ne 0) { throw "UE staging failed with exit code $LASTEXITCODE" }
$binaries = Join-Path $stage 'Windows/MyEngineRender/Binaries/Win64'
if (!(Test-Path -LiteralPath "$binaries/MyEngineRender.dll")) { throw "Runtime DLL missing from $binaries" }
Copy-Item -LiteralPath $project -Destination "$stage/Windows/MyEngineRender/MyEngineRender.uproject" -Force
Copy-Item -LiteralPath $hostBinary -Destination "$binaries/SzEngine Next.exe" -Force
$viewPath = Join-Path $PSScriptRoot '../assets/LightingSky/view.json'
if (Test-Path -LiteralPath $viewPath) {
    $view = Get-Content -LiteralPath $viewPath -Raw | ConvertFrom-Json
    $values = $view.position.x, $view.position.y, (-$view.position.z), $view.forward.x, $view.forward.y, (-$view.forward.z), $view.fov, $view.aspect
    $numbers = $values | ForEach-Object { ([double]$_).ToString('R',[Globalization.CultureInfo]::InvariantCulture) }
    Set-Content -Encoding Ascii "$stage/Windows/MyEngineRender/LightingSkyView.txt" ($numbers -join ' ')
}
Get-Item -LiteralPath "$binaries/SzEngine Next.exe"
