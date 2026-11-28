[CmdletBinding(SupportsShouldProcess = $true)]
param(
    [string]$ManifestPath,
    [string]$ThirdPartyRoot,
    [string]$BuildRoot,
    [string]$LogPath,
    [string]$ReportPath,
    [string[]]$Dependency,
    [ValidateSet('Debug', 'Release', 'RelWithDebInfo', 'MinSizeRel')][string]$Configuration,
    [switch]$SkipConfigure,
    [switch]$DryRun,
    [switch]$ContinueOnError
)

Set-StrictMode -Version 2.0
$ErrorActionPreference = 'Stop'

$scriptDirectory = Split-Path -Parent $MyInvocation.MyCommand.Path
Import-Module (Join-Path $scriptDirectory 'ThirdPartyDependencies.psm1') -Force

try {
    $manifest = Read-SzManifest -Path $ManifestPath
    $repositoryRoot = Get-SzRepositoryRoot
    $resolvedRoot = Resolve-SzThirdPartyRoot -Manifest $manifest -Override $ThirdPartyRoot

    if (-not $BuildRoot) {
        $BuildRoot = if ($manifest.defaultBuildRoot) {
            Resolve-SzPath -BasePath $repositoryRoot -Path $manifest.defaultBuildRoot
        }
        else {
            Join-Path $repositoryRoot 'build\ThirdParty'
        }
    }
    $BuildRoot = [IO.Path]::GetFullPath($BuildRoot)
    New-Item -ItemType Directory -Force -Path $BuildRoot | Out-Null

    $logRoot = if ($manifest.defaultLogRoot) {
        Resolve-SzPath -BasePath $repositoryRoot -Path $manifest.defaultLogRoot
    }
    else {
        Join-Path $repositoryRoot 'build\ThirdPartyLogs'
    }
    if (-not $LogPath) { $LogPath = Join-Path $logRoot 'BuildDependencies.log' }
    if (-not $ReportPath) { $ReportPath = Join-Path $logRoot 'DependencyBuild.json' }
    Open-SzLog -Path $LogPath

    $dependencies = Get-SzDependency -Manifest $manifest -Name $Dependency
    $requiresVcpkg = @($dependencies | Where-Object { $_.build.PSObject.Properties['requiresVcpkg'] -and $_.build.requiresVcpkg }).Count -gt 0
    $toolchain = @(Get-SzToolchain -IncludeOptional)
    $additionalRequired = @()
    if ($requiresVcpkg) { $additionalRequired += 'vcpkg' }
    Test-SzToolchainRequirements -Manifest $manifest -Toolchain $toolchain -IncludeOptional -AdditionalRequired $additionalRequired

    $cmake = @($toolchain | Where-Object { $_.Name -eq 'cmake' } | Select-Object -First 1)[0]
    $visualStudio = @($toolchain | Where-Object { $_.Name -eq 'visual-studio' } | Select-Object -First 1)[0]
    $windowsSdk = @($toolchain | Where-Object { $_.Name -eq 'windows-sdk' } | Select-Object -First 1)[0]
    $dxc = @($toolchain | Where-Object { $_.Name -eq 'dxc' } | Select-Object -First 1)[0]
    $vcpkg = @($toolchain | Where-Object { $_.Name -eq 'vcpkg' } | Select-Object -First 1)[0]
    if (-not $cmake) { throw 'CMake was not found.' }
    if (-not $visualStudio -or -not $visualStudio.Executable) { throw 'MSBuild was not found in the installed Visual Studio toolchain.' }

    $results = New-Object System.Collections.Generic.List[object]
    $failures = New-Object System.Collections.Generic.List[string]

    foreach ($item in $dependencies) {
        $sourceRoot = Join-Path $resolvedRoot $item.destination
        Write-SzLog -Level STEP -Message "Preparing build for '$($item.name)'."
        try {
            $state = Get-SzCheckoutState -RepositoryPath $sourceRoot -Dependency $item
            if (-not $state.IsGit) { throw "Source checkout '$($item.name)' is missing or is not a Git repository." }
            if ($state.Head -ne $item.pinnedCommit.ToLowerInvariant()) {
                throw "Source checkout '$($item.name)' is at '$($state.Head)', expected '$($item.pinnedCommit)'."
            }
            if (-not $state.Clean) { throw "Source checkout '$($item.name)' is dirty: $($state.DirtyFiles -join '; ')" }
            foreach ($submodule in @($state.Submodules)) {
                if (-not $submodule.Initialized -or -not $submodule.Matches -or $submodule.Dirty) {
                    throw "Submodule '$($submodule.Path)' of '$($item.name)' is not exact and clean."
                }
            }

            $effectiveConfiguration = if ($Configuration) { $Configuration } else { [string]$item.build.configuration }
            $dependencyBuildRoot = Join-Path (Join-Path $BuildRoot $item.name) $effectiveConfiguration
            New-Item -ItemType Directory -Force -Path $dependencyBuildRoot | Out-Null
            $commands = New-Object System.Collections.Generic.List[object]
            $environment = @{}

            if ($item.build.kind -eq 'cmake') {
                $sourcePath = Resolve-SzPath -BasePath $sourceRoot -Path ([string]$item.build.sourcePath)
                $generator = [string]$item.build.generator
                $architecture = [string]$item.build.architecture
                $configureArguments = @('-S', $sourcePath, '-B', $dependencyBuildRoot, '-G', $generator, '-A', $architecture)
                if ($item.build.PSObject.Properties['options']) {
                    foreach ($option in $item.build.options.PSObject.Properties) {
                        $configureArguments += "-D$($option.Name)=$($option.Value)"
                    }
                }
                if ($item.name -eq 'NRD' -and $dxc) {
                    $environment['DXC_PATH'] = $dxc.Executable
                }
                if ($item.name -eq 'RTXGI' -and $windowsSdk) {
                    $sdkDxil = Join-Path (Join-Path $windowsSdk.Path 'bin') (Join-Path $windowsSdk.Version 'x64')
                    if (Test-Path -LiteralPath $sdkDxil -PathType Container) {
                        $configureArguments += "-DRTXGI_API_D3D12_DXIL_PATH=$sdkDxil"
                    }
                }

                if (-not $SkipConfigure) {
                    $commands.Add([PSCustomObject]@{ name = 'configure'; executable = $cmake.Executable; arguments = $configureArguments; workingDirectory = $sourcePath })
                    if (-not $DryRun) {
                        Invoke-SzProcess -FilePath $cmake.Executable -Arguments $configureArguments -WorkingDirectory $sourcePath -Environment $environment | Out-Null
                    }
                }

                $buildArguments = @('--build', $dependencyBuildRoot, '--config', $effectiveConfiguration)
                if ($item.build.target) { $buildArguments += @('--target', [string]$item.build.target) }
                $buildArguments += @('--', '/m')
                $commands.Add([PSCustomObject]@{ name = 'build'; executable = $cmake.Executable; arguments = $buildArguments; workingDirectory = $sourcePath })
                if (-not $DryRun) {
                    Invoke-SzProcess -FilePath $cmake.Executable -Arguments $buildArguments -WorkingDirectory $sourcePath -Environment $environment | Out-Null
                }
            }
            elseif ($item.build.kind -eq 'msbuild') {
                $sourcePath = Resolve-SzPath -BasePath $sourceRoot -Path ([string]$item.build.sourcePath)
                $projects = @()
                if ($item.build.PSObject.Properties['projects']) {
                    $projects = @($item.build.projects | ForEach-Object { Resolve-SzPath -BasePath $sourceRoot -Path ([string]$_) })
                }
                elseif ($item.build.project) {
                    $projects = @(Resolve-SzPath -BasePath $sourceRoot -Path ([string]$item.build.project))
                }
                if ($projects.Count -eq 0) { throw "No MSBuild project was specified for '$($item.name)'." }

                $outputDirectory = Join-Path $dependencyBuildRoot 'out'
                $intermediateDirectory = Join-Path $dependencyBuildRoot 'int'
                New-Item -ItemType Directory -Force -Path $outputDirectory, $intermediateDirectory | Out-Null
                if ($vcpkg) { $environment['VCPKG_ROOT'] = $vcpkg.Path }

                foreach ($project in $projects) {
                    if (-not (Test-Path -LiteralPath $project -PathType Leaf)) { throw "MSBuild project does not exist: $project" }
                    $arguments = @(
                        $project,
                        '/nologo',
                        '/m',
                        '/restore',
                        '/verbosity:minimal',
                        "/p:Configuration=$effectiveConfiguration",
                        "/p:Platform=$($item.build.platform)",
                        "/p:OutDir=$($outputDirectory.TrimEnd('\') + '\')",
                        "/p:IntDir=$($intermediateDirectory.TrimEnd('\') + '\')"
                    )
                    if ($item.build.PSObject.Properties['arguments']) {
                        $arguments += @($item.build.arguments | ForEach-Object { [string]$_ })
                    }
                    $commands.Add([PSCustomObject]@{ name = 'build'; executable = $visualStudio.Executable; arguments = $arguments; workingDirectory = $sourcePath })
                    if (-not $DryRun) {
                        Invoke-SzProcess -FilePath $visualStudio.Executable -Arguments $arguments -WorkingDirectory $sourcePath -Environment $environment | Out-Null
                    }
                }
            }
            else {
                throw "Unsupported build kind '$($item.build.kind)' for '$($item.name)'."
            }

            $results.Add([PSCustomObject]@{
                name = $item.name
                pinnedCommit = $item.pinnedCommit
                configuration = $effectiveConfiguration
                buildRoot = $dependencyBuildRoot
                dryRun = [bool]$DryRun
                succeeded = $true
                commands = $commands.ToArray()
            })
            Write-SzLog -Level INFO -Message "Build completed for '$($item.name)'."
        }
        catch {
            $message = "$($item.name): $($_.Exception.Message)"
            $failures.Add($message)
            Write-SzLog -Level ERROR -Message $message
            $results.Add([PSCustomObject]@{
                name = $item.name
                pinnedCommit = $item.pinnedCommit
                configuration = if ($Configuration) { $Configuration } else { [string]$item.build.configuration }
                buildRoot = Join-Path (Join-Path $BuildRoot $item.name) (if ($Configuration) { $Configuration } else { [string]$item.build.configuration })
                dryRun = [bool]$DryRun
                succeeded = $false
                errors = @($_.Exception.Message)
            })
            if (-not $ContinueOnError) { throw }
        }
    }

    $buildReport = [ordered]@{
        schemaVersion = 1
        generatedAtUtc = [DateTime]::UtcNow.ToString('o')
        manifestVersion = $manifest.manifestVersion
        thirdPartyRoot = $resolvedRoot
        buildRoot = $BuildRoot
        dryRun = [bool]$DryRun
        results = $results.ToArray()
        valid = ($failures.Count -eq 0)
        failures = $failures.ToArray()
    }
    $reportParent = Split-Path -Parent ([IO.Path]::GetFullPath($ReportPath))
    New-Item -ItemType Directory -Force -Path $reportParent | Out-Null
    $temporaryReport = "$ReportPath.tmp"
    Set-Content -LiteralPath $temporaryReport -Value ($buildReport | ConvertTo-Json -Depth 10) -Encoding UTF8
    Move-Item -LiteralPath $temporaryReport -Destination $ReportPath -Force
    Write-SzLog -Level INFO -Message "Wrote machine-readable build report: $ReportPath"

    if ($failures.Count -gt 0) {
        throw ("Dependency build completed with errors:`n - " + ($failures -join "`n - "))
    }
    Write-SzLog -Level INFO -Message "Build succeeded for $($results.Count) dependency/dependencies."
    exit 0
}
catch {
    Write-SzLog -Level ERROR -Message $_.Exception.Message
    Write-Error -ErrorRecord $_
    exit 1
}
