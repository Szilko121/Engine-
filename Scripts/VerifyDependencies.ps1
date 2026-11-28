[CmdletBinding()]
param(
    [string]$ManifestPath,
    [string]$ThirdPartyRoot,
    [string]$LogPath,
    [string]$ReportPath,
    [string[]]$Dependency,
    [switch]$SkipToolchainCheck,
    [switch]$SkipLicenseCheck
)

Set-StrictMode -Version 2.0
$ErrorActionPreference = 'Stop'

$scriptDirectory = Split-Path -Parent $MyInvocation.MyCommand.Path
Import-Module (Join-Path $scriptDirectory 'ThirdPartyDependencies.psm1') -Force

try {
    $manifest = Read-SzManifest -Path $ManifestPath
    $repositoryRoot = Get-SzRepositoryRoot
    $resolvedRoot = Resolve-SzThirdPartyRoot -Manifest $manifest -Override $ThirdPartyRoot

    if (-not $LogPath) {
        $logRoot = if ($manifest.defaultLogRoot) {
            Resolve-SzPath -BasePath $repositoryRoot -Path $manifest.defaultLogRoot
        }
        else {
            Join-Path $repositoryRoot 'build\ThirdPartyLogs'
        }
        $LogPath = Join-Path $logRoot 'VerifyDependencies.log'
    }
    Open-SzLog -Path $LogPath

    if (-not $ReportPath) {
        $reportRoot = if ($manifest.defaultLogRoot) {
            Resolve-SzPath -BasePath $repositoryRoot -Path $manifest.defaultLogRoot
        }
        else {
            Join-Path $repositoryRoot 'build\ThirdPartyLogs'
        }
        $ReportPath = Join-Path $reportRoot 'DependencyVerification.json'
    }

    $toolchain = @()
    if (-not $SkipToolchainCheck) {
        Write-SzLog -Level STEP -Message 'Validating the Windows graphics toolchain.'
        $toolchain = @(Get-SzToolchain -IncludeOptional)
        Test-SzToolchainRequirements -Manifest $manifest -Toolchain $toolchain -IncludeOptional
    }

    $dependencies = Get-SzDependency -Manifest $manifest -Name $Dependency
    $dependencyReports = New-Object System.Collections.Generic.List[object]
    $failures = New-Object System.Collections.Generic.List[string]
    $licensesRoot = Join-Path $repositoryRoot 'Licenses'

    foreach ($item in $dependencies) {
        $target = Join-Path $resolvedRoot $item.destination
        Write-SzLog -Level STEP -Message "Verifying '$($item.name)' at $target"
        $state = Get-SzCheckoutState -RepositoryPath $target -Dependency $item
        $errors = New-Object System.Collections.Generic.List[string]

        if (-not $state.Exists) { $errors.Add('Checkout directory does not exist.') }
        if ($state.Exists -and -not $state.IsGit) { $errors.Add('Destination is not a Git checkout.') }
        if ($state.IsGit -and $state.Head -ne $item.pinnedCommit.ToLowerInvariant()) {
            $errors.Add("HEAD is '$($state.Head)', expected '$($item.pinnedCommit)'.")
        }
        if ($state.IsGit -and -not $state.Clean) {
            $errors.Add("Working tree is dirty: $($state.DirtyFiles -join '; ')")
        }
        if ($state.IsGit -and $state.Lfs -and -not $state.Lfs.Matches) {
            $errors.Add("Git LFS state does not match (expected=$($state.Lfs.Expected), declared=$($state.Lfs.Declared), pointers=$($state.Lfs.PointerCount)).")
        }

        $releaseTagCommit = $null
        if ($state.IsGit -and $item.releaseTag) {
            $tagResult = Invoke-SzGit -RepositoryPath $target -Arguments @('rev-parse', "refs/tags/$($item.releaseTag)^{commit}") -AllowFailure
            if ($tagResult.ExitCode -eq 0 -and $tagResult.Output) {
                $releaseTagCommit = ($tagResult.Output | Select-Object -Last 1).Trim().ToLowerInvariant()
            }
            if ($releaseTagCommit -ne $item.releaseTagCommit.ToLowerInvariant()) {
                $errors.Add("Release tag '$($item.releaseTag)' resolves to '$releaseTagCommit', expected '$($item.releaseTagCommit)'.")
            }
        }

        $submoduleReports = New-Object System.Collections.Generic.List[object]
        foreach ($submodule in @($state.Submodules)) {
            $submoduleReports.Add([PSCustomObject]@{
                path = $submodule.Path
                url = $submodule.url
                expectedCommit = $submodule.ExpectedCommit
                actualCommit = $submodule.ActualCommit
                initialized = $submodule.Initialized
                clean = (-not $submodule.Dirty)
                urlMatches = $submodule.UrlMatches
                matches = ($submodule.Initialized -and $submodule.Matches -and (-not $submodule.Dirty) -and $submodule.UrlMatches)
            })
            if (-not $submodule.Initialized) { $errors.Add("Submodule '$($submodule.Path)' is not initialized.") }
            if ($submodule.Initialized -and -not $submodule.Matches) {
                $errors.Add("Submodule '$($submodule.Path)' is '$($submodule.ActualCommit)', expected '$($submodule.ExpectedCommit)'.")
            }
            if ($submodule.Dirty) { $errors.Add("Submodule '$($submodule.Path)' is dirty.") }
            if (-not $submodule.UrlMatches) { $errors.Add("Submodule '$($submodule.Path)' URL does not match the manifest.") }
        }

        $licenseReports = New-Object System.Collections.Generic.List[object]
        if (-not $SkipLicenseCheck) {
            foreach ($license in @(Test-SzLicenseFiles -RepositoryPath $target -LicensesRoot $licensesRoot -Dependency $item)) {
                $licenseReports.Add([PSCustomObject]@{
                    sourcePath = $license.SourcePath
                    destinationPath = $license.DestinationPath
                    expectedSHA256 = $license.ExpectedSHA256
                    sourceSHA256 = $license.SourceSHA256
                    destinationSHA256 = $license.DestinationSHA256
                    matches = $license.Matches
                })
                if (-not $license.Matches) {
                    $errors.Add("License copy/hash mismatch for '$($license.SourcePath)' -> '$($license.DestinationPath)'.")
                }
            }
        }

        $dependencyReport = [PSCustomObject]@{
            name = $item.name
            displayName = $item.displayName
            url = $item.url
            destination = $target
            releaseTag = $item.releaseTag
            releaseTagStatus = $item.releaseTagStatus
            releaseTagCommit = $item.releaseTagCommit
            pinnedCommit = $item.pinnedCommit
            pinIsReleaseTag = $item.pinIsReleaseTag
            head = $state.Head
            clean = $state.Clean
            gitLfs = if ($state.Lfs) {
                [PSCustomObject]@{
                    expected = $state.Lfs.Expected
                    declared = $state.Lfs.Declared
                    pointerCount = $state.Lfs.PointerCount
                    matches = $state.Lfs.Matches
                }
            }
            else { $null }
            submodules = $submoduleReports.ToArray()
            licenses = $licenseReports.ToArray()
            valid = ($errors.Count -eq 0)
            errors = $errors.ToArray()
        }
        $dependencyReports.Add($dependencyReport)

        if ($errors.Count -gt 0) {
            foreach ($message in $errors) { Write-SzLog -Level ERROR -Message "$($item.name): $message" }
            $failures.Add("$($item.name): $($errors -join '; ')")
        }
        else {
            Write-SzLog -Level INFO -Message "Verified '$($item.name)' at exact commit $($state.Head)."
        }
    }

    $report = [ordered]@{
        schemaVersion = 1
        generatedAtUtc = [DateTime]::UtcNow.ToString('o')
        manifestVersion = $manifest.manifestVersion
        manifestPath = [IO.Path]::GetFullPath($(if ($ManifestPath) { $ManifestPath } else { Get-SzDefaultManifestPath }))
        thirdPartyRoot = $resolvedRoot
        toolchain = @($toolchain | ForEach-Object {
            [PSCustomObject]@{ name = $_.Name; version = $_.Version; path = $_.Path; executable = $_.Executable }
        })
        dependencies = $dependencyReports.ToArray()
        valid = ($failures.Count -eq 0)
        failures = $failures.ToArray()
    }

    $reportParent = Split-Path -Parent ([IO.Path]::GetFullPath($ReportPath))
    New-Item -ItemType Directory -Force -Path $reportParent | Out-Null
    $reportJson = $report | ConvertTo-Json -Depth 10
    $temporaryReport = "$ReportPath.tmp"
    Set-Content -LiteralPath $temporaryReport -Value $reportJson -Encoding UTF8
    Move-Item -LiteralPath $temporaryReport -Destination $ReportPath -Force
    Write-SzLog -Level INFO -Message "Wrote machine-readable verification report: $ReportPath"

    if ($failures.Count -gt 0) {
        throw ("Dependency verification failed:`n - " + ($failures -join "`n - "))
    }

    Write-SzLog -Level INFO -Message "Verification succeeded for $($dependencyReports.Count) dependency checkout(s)."
    exit 0
}
catch {
    Write-SzLog -Level ERROR -Message $_.Exception.Message
    Write-Error -ErrorRecord $_
    exit 1
}
