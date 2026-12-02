[CmdletBinding()]
param([string]$OutputDirectory = 'build\reflection-demo', [switch]$NoLaunch)
$ErrorActionPreference = 'Stop'
Push-Location (Join-Path $PSScriptRoot '..')
try {
    $root = (Get-Location).Path
    $project = Join-Path $root 'Projects\My Project'
    $scene = Join-Path $project 'Assets\Scenes\Reflection Room Reference.szscene'
    $build = Join-Path $root 'build\vs2022'
    $output = [IO.Path]::GetFullPath($OutputDirectory)
    if (!(Test-Path -LiteralPath $scene -PathType Leaf)) { throw 'Reflection scene not found. Run this from the demo branch.' }
    if (Test-Path -LiteralPath (Join-Path $output 'My_Project_Windows')) {
        $output = Join-Path $output ('Run-' + (Get-Date -Format 'yyyyMMdd-HHmmssfff'))
    }
    & (Join-Path $PSScriptRoot 'PrepareReflectionRoom.ps1')
    & (Join-Path $PSScriptRoot 'PrepareGIWindowRoom.ps1')
    if (-not (Get-Command cmake -ErrorAction SilentlyContinue)) { throw 'Install CMake and Visual Studio 2022 Desktop development with C++ first.' }
    & cmake -S editor -B $build -G 'Visual Studio 17 2022' -A x64
    if ($LASTEXITCODE -ne 0) { throw "CMake configure failed ($LASTEXITCODE)." }
    & cmake --build $build --config Release --target SzEditorApp
    if ($LASTEXITCODE -ne 0) { throw "Editor build failed ($LASTEXITCODE)." }
    $editor = Join-Path $build 'bin\Release\SzEngine Next.exe'
    if (!(Test-Path -LiteralPath $editor -PathType Leaf)) { throw 'Editor executable missing.' }
    $args = "--project ""$project"" --scene ""$scene"" --export-windows ""$output"" --render-size 1500 800"
    $proc = Start-Process -FilePath $editor -WorkingDirectory $root -ArgumentList $args -Wait -PassThru
    if ($proc.ExitCode -ne 0) { throw "Export failed with exit code $($proc.ExitCode). Check the editor log." }
    $player = Join-Path $output 'My_Project_Windows\My_Project.exe'
    $content = Join-Path $output 'My_Project_Windows\SzContent\My_Project.szgame'
    if (!(Test-Path -LiteralPath $player -PathType Leaf) -or !(Test-Path -LiteralPath $content -PathType Leaf)) {
        throw 'The packaged executable or content vault was not created.'
    }
    $photo = Join-Path $project 'References\Reflection Room Reference.jpg'
    if (!(Test-Path -LiteralPath $photo -PathType Leaf)) { throw 'Reflection room comparison photo is missing.' }
    $exportedPhoto = Join-Path (Split-Path -Parent $player) 'Reflection Room Reference.jpg'
    Copy-Item -LiteralPath $photo -Destination $exportedPhoto
    Write-Host "REFERENCE: $exportedPhoto"
    Write-Host "EDITOR: $editor"
    Write-Host "PLAYER: $player"
    if (!$NoLaunch) { Start-Process -FilePath $player -WorkingDirectory (Split-Path -Parent $player) -ArgumentList '--render-size 1500 800' }
} finally { Pop-Location }
