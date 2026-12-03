[CmdletBinding()]
param(
    [string]$OutputDirectory = 'build\reflection-demo',
    [string]$BuildDirectory = 'build\vs2022',
    [switch]$NoLaunch,
    [switch]$EditorOnly,
    [switch]$IncludeGIWindowRoom
)
$ErrorActionPreference = 'Stop'
Push-Location (Join-Path $PSScriptRoot '..')
try {
    $root = (Get-Location).Path
    $project = Join-Path $root 'Projects\My Project'
    $scene = Join-Path $project 'Assets\Scenes\Reflection Room Reference.szscene'
    $build = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($BuildDirectory)
    $output = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputDirectory)
    $photo = Join-Path $project 'References\Reflection Room Reference.jpg'
    if (!(Test-Path -LiteralPath $scene -PathType Leaf)) { throw 'Reflection scene not found. Run this from the demo branch.' }
    if (Test-Path -LiteralPath (Join-Path $output 'My_Project_Windows')) {
        $output = Join-Path $output ('Run-' + (Get-Date -Format 'yyyyMMdd-HHmmssfff'))
    }
    if (!(Test-Path -LiteralPath $photo -PathType Leaf)) { throw 'Reflection room comparison photo is missing. Finish the Git checkout first.' }
    if (-not (Get-Command cmake -ErrorAction SilentlyContinue)) { throw 'Install CMake and Visual Studio 2022 Desktop development with C++ first.' }

    # Budget separately for generated assets, compiler artifacts and for the
    # export, which temporarily holds both the staging folder and the vault.
    # These are conservative minimums, not an estimate of final output size.
    $budgets = @{}
    function Add-SpaceBudget([string]$Path, [long]$Bytes) {
        $drive = [IO.Path]::GetPathRoot($Path)
        if (!$budgets.ContainsKey($drive)) { $budgets[$drive] = [long]0 }
        $budgets[$drive] += $Bytes
    }
    Add-SpaceBudget $project 1GB
    if ($IncludeGIWindowRoom) { Add-SpaceBudget $project 512MB }
    Add-SpaceBudget $build 2GB
    if (!$EditorOnly) { Add-SpaceBudget $output 4GB }
    foreach ($drive in $budgets.Keys) {
        $info = [IO.DriveInfo]::new($drive)
        if (!$info.IsReady) { throw "Drive $drive is not ready." }
        $needed = $budgets[$drive]
        $available = $info.AvailableFreeSpace
        if ($available -lt $needed) {
            throw ('Not enough free space on {0}: {1:N1} GiB free, at least {2:N1} GiB needed for this script. Free up space or use -BuildDirectory and -OutputDirectory on another drive. Use -EditorOnly to skip game packaging.' -f $drive, ($available / 1GB), ($needed / 1GB))
        }
    }

    & (Join-Path $PSScriptRoot 'PrepareReflectionRoom.ps1')
    if ($IncludeGIWindowRoom) { & (Join-Path $PSScriptRoot 'PrepareGIWindowRoom.ps1') }
    & cmake -S editor -B $build -G 'Visual Studio 17 2022' -A x64
    if ($LASTEXITCODE -ne 0) { throw "CMake configure failed ($LASTEXITCODE)." }
    & cmake --build $build --config Release --target SzEditorApp
    if ($LASTEXITCODE -ne 0) { throw "Editor build failed ($LASTEXITCODE)." }
    $editor = Join-Path $build 'bin\Release\SzEngine Next.exe'
    if (!(Test-Path -LiteralPath $editor -PathType Leaf)) { throw 'Editor executable missing.' }
    if ($EditorOnly) {
        Write-Host "EDITOR: $editor"
        Write-Host "REFERENCE: $photo"
        if (!$NoLaunch) {
            $editorArgs = "--project ""$project"" --scene ""$scene"" --render-size 1500 800"
            Start-Process -FilePath $editor -WorkingDirectory $root -ArgumentList $editorArgs
        }
        return
    }
    $args = "--project ""$project"" --scene ""$scene"" --export-windows ""$output"" --render-size 1500 800"
    $proc = Start-Process -FilePath $editor -WorkingDirectory $root -ArgumentList $args -Wait -PassThru
    if ($proc.ExitCode -ne 0) { throw "Export failed with exit code $($proc.ExitCode). Check the editor log." }
    $player = Join-Path $output 'My_Project_Windows\My_Project.exe'
    $content = Join-Path $output 'My_Project_Windows\SzContent\My_Project.szgame'
    if (!(Test-Path -LiteralPath $player -PathType Leaf) -or !(Test-Path -LiteralPath $content -PathType Leaf)) {
        throw 'The packaged executable or content vault was not created.'
    }
    $exportedPhoto = Join-Path (Split-Path -Parent $player) 'Reflection Room Reference.jpg'
    Copy-Item -LiteralPath $photo -Destination $exportedPhoto
    Write-Host "REFERENCE: $exportedPhoto"
    Write-Host "EDITOR: $editor"
    Write-Host "PLAYER: $player"
    if (!$NoLaunch) { Start-Process -FilePath $player -WorkingDirectory (Split-Path -Parent $player) -ArgumentList '--render-size 1500 800' }
} finally { Pop-Location }
