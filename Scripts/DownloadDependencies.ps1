[CmdletBinding(SupportsShouldProcess = $true)]
param(
    [string]$ManifestPath,
    [string]$ThirdPartyRoot,
    [string]$LogPath,
    [string[]]$Dependency,
    [switch]$SkipLicenseSync,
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
    New-Item -ItemType Directory -Force -Path $resolvedRoot | Out-Null

    if (-not $LogPath) {
        $logRoot = if ($manifest.defaultLogRoot) {
            Resolve-SzPath -BasePath $repositoryRoot -Path $manifest.defaultLogRoot
        }
        else {
            Join-Path $repositoryRoot 'build\ThirdPartyLogs'
        }
        $LogPath = Join-Path $logRoot 'DownloadDependencies.log'
    }
    Open-SzLog -Path $LogPath

    Write-SzLog -Level STEP -Message 'Downloading immutable third-party dependency checkouts.'
    Write-SzLog -Level INFO -Message "Manifest: $([IO.Path]::GetFullPath($(if ($ManifestPath) { $ManifestPath } else { Get-SzDefaultManifestPath })))"
    Write-SzLog -Level INFO -Message "ThirdParty root: $resolvedRoot"
    Write-SzLog -Level INFO -Message "Selected dependencies: $((@($manifest.dependencies | Where-Object { -not $Dependency -or $_.name -in $Dependency } | ForEach-Object { $_.name })) -join ', ')"

    $dependencies = Get-SzDependency -Manifest $manifest -Name $Dependency
    $failures = New-Object System.Collections.Generic.List[string]
    $completed = New-Object System.Collections.Generic.List[string]

    foreach ($item in $dependencies) {
        $target = Join-Path $resolvedRoot $item.destination
        Write-SzLog -Level STEP -Message "Processing $($item.name) -> $target"
        try {
            if ($PSCmdlet.ShouldProcess($target, "Check out $($item.pinnedCommit)")) {
                Ensure-SzExactCheckout -RepositoryPath $target -Dependency $item
                $state = Get-SzCheckoutState -RepositoryPath $target -Dependency $item
                if (-not $state.IsGit) { throw "Checkout '$($item.name)' is not a Git repository." }
                if ($state.Head -ne $item.pinnedCommit.ToLowerInvariant()) {
                    throw "Checkout '$($item.name)' is at '$($state.Head)', expected '$($item.pinnedCommit)'."
                }
                if (-not $state.Clean) {
                    throw "Checkout '$($item.name)' is dirty after checkout: $($state.DirtyFiles -join '; ')"
                }
                if (-not $state.Lfs.Matches) {
                    throw "Git LFS declaration/pointer state for '$($item.name)' does not match the manifest."
                }
                foreach ($submodule in @($state.Submodules)) {
                    if (-not $submodule.Initialized -or -not $submodule.Matches -or $submodule.Dirty -or -not $submodule.UrlMatches) {
                        throw "Submodule '$($submodule.Path)' of '$($item.name)' is not at the exact clean pinned commit."
                    }
                }

                if (-not $SkipLicenseSync) {
                    $licensesRoot = Join-Path $repositoryRoot 'Licenses'
                    Sync-SzLicenseFiles -RepositoryPath $target -LicensesRoot $licensesRoot -Dependency $item | Out-Null
                }
                $completed.Add($item.name)
                Write-SzLog -Level INFO -Message "Completed '$($item.name)' at $($item.pinnedCommit)."
            }
        }
        catch {
            $message = "$($item.name): $($_.Exception.Message)"
            $failures.Add($message)
            Write-SzLog -Level ERROR -Message $message
            if (-not $ContinueOnError) { throw }
        }
    }

    if ($failures.Count -gt 0) {
        throw ("Dependency download completed with errors:`n - " + ($failures -join "`n - "))
    }

    Write-SzLog -Level INFO -Message "Download complete. Checked out $($completed.Count) dependency checkout(s)."
    exit 0
}
catch {
    if (Get-Variable -Name SzLogFile -Scope Script -ErrorAction SilentlyContinue) {
        Write-SzLog -Level ERROR -Message $_.Exception.Message
    }
    Write-Error -ErrorRecord $_
    exit 1
}
