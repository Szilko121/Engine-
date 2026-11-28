Set-StrictMode -Version 2.0

$script:SzLogFile = $null
$script:SzLogConsole = $true

function Get-SzRepositoryRoot {
    [CmdletBinding()]
    param()
    return (Split-Path -Parent $PSScriptRoot)
}

function Get-SzDefaultManifestPath {
    [CmdletBinding()]
    param()
    return (Join-Path $PSScriptRoot 'ThirdPartyDependencies.json')
}

function Open-SzLog {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory = $true)][string]$Path
    )

    $fullPath = [IO.Path]::GetFullPath($Path)
    $parent = Split-Path -Parent $fullPath
    if ($parent) {
        New-Item -ItemType Directory -Force -Path $parent | Out-Null
    }
    $script:SzLogFile = $fullPath
    $header = @(
        "SzEngine dependency log",
        "Started: $([DateTime]::UtcNow.ToString('o'))",
        "PowerShell: $($PSVersionTable.PSVersion)",
        "Computer: $env:COMPUTERNAME",
        ""
    )
    Set-Content -LiteralPath $fullPath -Value $header -Encoding UTF8
    Write-SzLog -Level INFO -Message "Logging to $fullPath"
}

function Write-SzLog {
    [CmdletBinding()]
    param(
        [ValidateSet('INFO', 'WARN', 'ERROR', 'STEP')][string]$Level = 'INFO',
        [Parameter(Mandatory = $true)][AllowEmptyString()][string]$Message
    )

    $timestamp = [DateTime]::UtcNow.ToString('yyyy-MM-ddTHH:mm:ss.fffZ')
    $line = "[$timestamp] [$Level] $Message"
    if ($script:SzLogFile) {
        Add-Content -LiteralPath $script:SzLogFile -Value $line -Encoding UTF8
    }
    if ($script:SzLogConsole -or $Level -eq 'ERROR') {
        switch ($Level) {
            'ERROR' { Write-Host $line -ForegroundColor Red }
            'WARN'  { Write-Host $line -ForegroundColor Yellow }
            'STEP'  { Write-Host $line -ForegroundColor Cyan }
            default { Write-Host $line }
        }
    }
}

function Read-SzManifest {
    [CmdletBinding()]
    param(
        [string]$Path
    )

    if (-not $Path) {
        $Path = Get-SzDefaultManifestPath
    }
    $fullPath = [IO.Path]::GetFullPath($Path)
    if (-not (Test-Path -LiteralPath $fullPath -PathType Leaf)) {
        throw "Dependency manifest not found: $fullPath"
    }

    try {
        $manifest = Get-Content -LiteralPath $fullPath -Raw -Encoding UTF8 | ConvertFrom-Json
    }
    catch {
        throw "Cannot parse dependency manifest '$fullPath': $($_.Exception.Message)"
    }

    if ($manifest.schemaVersion -ne 1) {
        throw "Unsupported dependency manifest schema version '$($manifest.schemaVersion)'."
    }
    if (-not $manifest.dependencies -or @($manifest.dependencies).Count -eq 0) {
        throw "Dependency manifest '$fullPath' contains no dependencies."
    }

    $names = @{}
    foreach ($dependency in @($manifest.dependencies)) {
        if (-not $dependency.name -or -not $dependency.destination -or -not $dependency.url) {
            throw "Every manifest dependency requires name, destination, and url."
        }
        if ($names.ContainsKey($dependency.name)) {
            throw "Duplicate dependency name '$($dependency.name)' in manifest."
        }
        $names[$dependency.name] = $true
        if ($dependency.pinnedCommit -notmatch '^[0-9a-fA-F]{40}$') {
            throw "Dependency '$($dependency.name)' has an invalid pinnedCommit."
        }
        if ($dependency.releaseTag -and $dependency.releaseTagCommit -notmatch '^[0-9a-fA-F]{40}$') {
            throw "Dependency '$($dependency.name)' has a release tag but no valid releaseTagCommit."
        }
        if ($dependency.pinIsReleaseTag -and $dependency.pinnedCommit -ne $dependency.releaseTagCommit) {
            throw "Dependency '$($dependency.name)' says its pin is the release tag, but the commits differ."
        }
        Assert-SzSafeRelativePath -Path $dependency.destination -Label "$($dependency.name).destination"
        foreach ($license in @($dependency.licenses)) {
            Assert-SzSafeRelativePath -Path $license.sourcePath -Label "$($dependency.name).license.sourcePath"
            Assert-SzSafeRelativePath -Path $license.destinationPath -Label "$($dependency.name).license.destinationPath"
            if ($license.sha256 -notmatch '^[0-9a-fA-F]{64}$') {
                throw "Dependency '$($dependency.name)' has a license with an invalid SHA-256."
            }
        }
        foreach ($submodule in @($dependency.submodules)) {
            Assert-SzSafeRelativePath -Path $submodule.path -Label "$($dependency.name).submodule.path"
            if ($submodule.commit -notmatch '^[0-9a-fA-F]{40}$') {
                throw "Dependency '$($dependency.name)' has a submodule with an invalid commit."
            }
        }
    }

    return $manifest
}

function Assert-SzSafeRelativePath {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory = $true)][string]$Path,
        [string]$Label = 'Path'
    )

    if ([IO.Path]::IsPathRooted($Path)) {
        throw "$Label must be relative, but is '$Path'."
    }
    $parts = $Path -split '[\\/]'
    if ($parts -contains '..' -or [string]::IsNullOrWhiteSpace($Path)) {
        throw "$Label must not contain '..' or be empty: '$Path'."
    }
}

function Resolve-SzPath {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory = $true)][string]$BasePath,
        [Parameter(Mandatory = $true)][string]$Path
    )
    if ([IO.Path]::IsPathRooted($Path)) {
        return [IO.Path]::GetFullPath($Path)
    }
    return [IO.Path]::GetFullPath((Join-Path $BasePath $Path))
}

function Resolve-SzThirdPartyRoot {
    [CmdletBinding()]
    param(
        $Manifest,
        [string]$Override
    )

    if (-not $Override) { $Override = $env:SZ_THIRDPARTY_ROOT }
    if ($Override) {
        return [IO.Path]::GetFullPath($Override)
    }

    $repositoryRoot = Get-SzRepositoryRoot
    $relative = if ($Manifest -and $Manifest.defaultThirdPartyRoot) {
        $Manifest.defaultThirdPartyRoot
    }
    else {
        'ThirdParty'
    }
    return [IO.Path]::GetFullPath((Join-Path $repositoryRoot $relative))
}

function Get-SzDependency {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory = $true)]$Manifest,
        [string[]]$Name
    )

    $all = @($Manifest.dependencies)
    if (-not $Name -or $Name.Count -eq 0) {
        return $all
    }
    $requested = @{}
    foreach ($item in $Name) { $requested[$item.ToLowerInvariant()] = $true }
    $selected = @($all | Where-Object { $requested.ContainsKey($_.name.ToLowerInvariant()) })
    $missing = @($Name | Where-Object { $_ -notin @($selected | ForEach-Object { $_.name }) })
    if ($missing.Count -gt 0) {
        throw "Unknown dependency name(s): $($missing -join ', ')."
    }
    return $selected
}

function Invoke-SzProcess {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory = $true)][string]$FilePath,
        [string[]]$Arguments = @(),
        [string]$WorkingDirectory,
        [hashtable]$Environment,
        [switch]$AllowFailure
    )

    $savedEnvironment = @{}
    if ($Environment) {
        foreach ($key in $Environment.Keys) {
            $savedEnvironment[$key] = [Environment]::GetEnvironmentVariable($key, 'Process')
            [Environment]::SetEnvironmentVariable($key, [string]$Environment[$key], 'Process')
        }
    }

    $output = New-Object System.Collections.Generic.List[string]
    try {
        Write-SzLog -Level INFO -Message ("Command: `"$FilePath`" " + (($Arguments | ForEach-Object { if ($_ -match '\s') { '"' + $_ + '"' } else { $_ } }) -join ' '))
        if ($WorkingDirectory) {
            Push-Location -LiteralPath $WorkingDirectory
        }
        try {
            & $FilePath @Arguments 2>&1 | ForEach-Object {
                $line = [string]$_
                $output.Add($line)
                Write-SzLog -Level INFO -Message $line
            }
            $exitCode = if ($null -eq $LASTEXITCODE) { 0 } else { [int]$LASTEXITCODE }
        }
        finally {
            if ($WorkingDirectory) { Pop-Location }
        }
    }
    finally {
        foreach ($key in $savedEnvironment.Keys) {
            [Environment]::SetEnvironmentVariable($key, $savedEnvironment[$key], 'Process')
        }
    }

    if ($exitCode -ne 0 -and -not $AllowFailure) {
        throw "Command failed with exit code $exitCode`: $FilePath $($Arguments -join ' ')"
    }

    return [PSCustomObject]@{
        ExitCode = $exitCode
        Output = $output.ToArray()
    }
}

function Get-SzCommandPath {
    [CmdletBinding()]
    param([string]$Name)
    $command = Get-Command $Name -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($command) { return $command.Source }
    return $null
}

function Invoke-SzGit {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory = $true)][string]$RepositoryPath,
        [Parameter(Mandatory = $true)][string[]]$Arguments,
        [switch]$AllowFailure,
        [hashtable]$Environment
    )

    $git = Get-SzCommandPath -Name 'git'
    if (-not $git) { throw 'Git was not found on PATH.' }
    return Invoke-SzProcess -FilePath $git -Arguments (@('-C', $RepositoryPath) + $Arguments) -AllowFailure:$AllowFailure -Environment $Environment
}

function Get-SzGitHead {
    [CmdletBinding()]
    param([Parameter(Mandatory = $true)][string]$RepositoryPath)
    $result = Invoke-SzGit -RepositoryPath $RepositoryPath -Arguments @('rev-parse', 'HEAD') -AllowFailure
    if ($result.ExitCode -ne 0) { return $null }
    return ($result.Output | Select-Object -Last 1).Trim().ToLowerInvariant()
}

function Get-SzGitDirtyFiles {
    [CmdletBinding()]
    param([Parameter(Mandatory = $true)][string]$RepositoryPath)
    $result = Invoke-SzGit -RepositoryPath $RepositoryPath -Arguments @('status', '--porcelain=v1', '--untracked-files=all') -AllowFailure
    if ($result.ExitCode -ne 0) { throw "Cannot inspect Git status in '$RepositoryPath'." }
    return @($result.Output | Where-Object { -not [string]::IsNullOrWhiteSpace($_) })
}

function Test-SzVersionAtLeast {
    [CmdletBinding()]
    param(
        [AllowNull()][string]$Actual,
        [Parameter(Mandatory = $true)][string]$Minimum
    )
    if ([string]::IsNullOrWhiteSpace($Actual)) { return $false }
    try {
        return ([version]$Actual -ge [version]$Minimum)
    }
    catch {
        return ($Actual -ge $Minimum)
    }
}

function Find-SzVisualStudio {
    [CmdletBinding()]
    param()

    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (-not (Test-Path -LiteralPath $vswhere -PathType Leaf)) {
        return $null
    }

    $installation = Invoke-SzProcess -FilePath $vswhere -Arguments @(
        '-latest', '-products', '*', '-requires', 'Microsoft.VisualStudio.Component.VC.Tools.x86.x64',
        '-property', 'installationPath'
    ) -AllowFailure
    if ($installation.ExitCode -ne 0 -or -not $installation.Output) { return $null }
    $path = ($installation.Output | Select-Object -Last 1).Trim()
    if (-not (Test-Path -LiteralPath $path -PathType Container)) { return $null }

    $versionResult = Invoke-SzProcess -FilePath $vswhere -Arguments @(
        '-latest', '-products', '*', '-requires', 'Microsoft.VisualStudio.Component.VC.Tools.x86.x64',
        '-property', 'catalog_productDisplayVersion'
    ) -AllowFailure
    $version = if ($versionResult.ExitCode -eq 0 -and $versionResult.Output) {
        ($versionResult.Output | Select-Object -Last 1).Trim()
    }
    else { $null }

    $msbuild = Join-Path $path 'MSBuild\Current\Bin\MSBuild.exe'
    return [PSCustomObject]@{
        Name = 'visual-studio'
        Version = $version
        Path = $path
        Executable = if (Test-Path -LiteralPath $msbuild -PathType Leaf) { $msbuild } else { $null }
    }
}

function Find-SzWindowsSdk {
    [CmdletBinding()]
    param()

    $candidateRoots = New-Object System.Collections.Generic.List[string]
    foreach ($registryPath in @(
        'HKLM:\SOFTWARE\Microsoft\Windows Kits\Installed Roots',
        'HKLM:\SOFTWARE\WOW6432Node\Microsoft\Windows Kits\Installed Roots'
    )) {
        if (Test-Path -LiteralPath $registryPath) {
            $registeredRoot = (Get-ItemProperty -LiteralPath $registryPath -ErrorAction SilentlyContinue).KitsRoot10
            if ($registeredRoot) { $candidateRoots.Add([string]$registeredRoot) }
        }
    }
    if (${env:ProgramFiles(x86)}) {
        $candidateRoots.Add((Join-Path ${env:ProgramFiles(x86)} 'Windows Kits\10'))
    }
    if ($env:ProgramFiles) {
        $candidateRoots.Add((Join-Path $env:ProgramFiles 'Windows Kits\10'))
    }

    $kitsRoot = $null
    $versions = @()
    foreach ($candidate in $candidateRoots) {
        if (-not (Test-Path -LiteralPath (Join-Path $candidate 'Include') -PathType Container)) { continue }
        $candidateVersions = @(Get-ChildItem -LiteralPath (Join-Path $candidate 'Include') -Directory -ErrorAction SilentlyContinue |
            Where-Object { $_.Name -match '^10\.\d+\.\d+\.\d+$' } |
            Sort-Object { [version]$_.Name } -Descending)
        if ($candidateVersions.Count -gt 0) {
            $kitsRoot = $candidate
            $versions = $candidateVersions
            break
        }
    }
    if (-not $kitsRoot -or $versions.Count -eq 0) { return $null }
    $selected = $versions[0]

    return [PSCustomObject]@{
        Name = 'windows-sdk'
        Version = $selected.Name
        Path = $kitsRoot
        Executable = $null
    }
}

function Find-SzDxc {
    [CmdletBinding()]
    param([string]$Path)

    $candidates = New-Object System.Collections.Generic.List[string]
    if ($Path) { $candidates.Add($Path) }
    if ($env:DXC_PATH) { $candidates.Add((Join-Path $env:DXC_PATH 'dxc.exe')) }
    $command = Get-SzCommandPath -Name 'dxc'
    if ($command) { $candidates.Add($command) }
    if ($env:VULKAN_SDK) { $candidates.Add((Join-Path $env:VULKAN_SDK 'Bin\dxc.exe')) }
    if ($env:ProgramFiles) { $candidates.Add((Join-Path $env:ProgramFiles 'Microsoft Visual Studio\2022\Community\VC\Tools\MSVC\*\bin\Hostx64\x64\dxc.exe')) }

    $selected = $candidates | Where-Object { $_ -and (Test-Path -LiteralPath $_ -PathType Leaf) } | Select-Object -First 1
    if (-not $selected) { return $null }

    $result = Invoke-SzProcess -FilePath $selected -Arguments @('--version') -AllowFailure
    $text = $result.Output -join ' '
    $match = [regex]::Match($text, '(?<version>\d+\.\d+\.\d+(?:\.\d+)?)')
    $version = if ($match.Success) { $match.Groups['version'].Value } else { $null }

    return [PSCustomObject]@{
        Name = 'dxc'
        Version = $version
        Path = (Split-Path -Parent $selected)
        Executable = (Resolve-Path -LiteralPath $selected).Path
    }
}

function Find-SzVcpkg {
    [CmdletBinding()]
    param()

    $candidates = New-Object System.Collections.Generic.List[string]
    if ($env:VCPKG_ROOT) { $candidates.Add((Join-Path $env:VCPKG_ROOT 'vcpkg.exe')) }
    $command = Get-SzCommandPath -Name 'vcpkg'
    if ($command) { $candidates.Add($command) }
    if (${env:ProgramFiles(x86)}) {
        $candidates.Add((Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcpkg.exe'))
    }
    $visualStudio = Find-SzVisualStudio
    if ($visualStudio) {
        $candidates.Add((Join-Path $visualStudio.Path 'vc\vcpkg\vcpkg.exe'))
        $candidates.Add((Join-Path $visualStudio.Path 'vc\vcpkg\vcpkg-cmd.cmd'))
    }

    $selected = $candidates | Where-Object { $_ -and (Test-Path -LiteralPath $_ -PathType Leaf) } | Select-Object -First 1
    if (-not $selected) { return $null }
    $result = Invoke-SzProcess -FilePath $selected -Arguments @('version') -AllowFailure
    $text = $result.Output -join ' '
    $match = [regex]::Match($text, '(?<year>\d{4})[.-](?<month>\d{2})[.-](?<day>\d{2})')
    $version = if ($match.Success) {
        "$($match.Groups['year'].Value).$($match.Groups['month'].Value).$($match.Groups['day'].Value)"
    }
    else { $text.Trim() }
    return [PSCustomObject]@{
        Name = 'vcpkg'
        Version = if ($match.Success) { $match.Groups['version'].Value } else { $text.Trim() }
        Path = (Split-Path -Parent $selected)
        Executable = (Resolve-Path -LiteralPath $selected).Path
    }
}

function Get-SzToolchain {
    [CmdletBinding()]
    param(
        [string]$DxcPath,
        [switch]$IncludeOptional
    )

    $tools = New-Object System.Collections.Generic.List[object]
    $git = Get-SzCommandPath -Name 'git'
    if ($git) {
        $result = Invoke-SzProcess -FilePath $git -Arguments @('--version') -AllowFailure
        $match = [regex]::Match(($result.Output -join ' '), 'git version (?<version>\d+(?:\.\d+)+)')
        $tools.Add([PSCustomObject]@{
            Name = 'Git'; Version = if ($match.Success) { $match.Groups['version'].Value } else { $null }
            Path = (Split-Path -Parent $git); Executable = $git
        })
    }

    $gitLfs = Get-SzCommandPath -Name 'git-lfs'
    if (-not $gitLfs) { $gitLfs = Get-SzCommandPath -Name 'git lfs' }
    if ($gitLfs) {
        $result = Invoke-SzProcess -FilePath $gitLfs -Arguments @('version') -AllowFailure
        $match = [regex]::Match(($result.Output -join ' '), '(?<version>\d+(?:\.\d+)+)')
        $tools.Add([PSCustomObject]@{
            Name = 'git-lfs'; Version = if ($match.Success) { $match.Groups['version'].Value } else { $null }
            Path = (Split-Path -Parent $gitLfs); Executable = $gitLfs
        })
    }

    $cmake = Get-SzCommandPath -Name 'cmake'
    if ($cmake) {
        $result = Invoke-SzProcess -FilePath $cmake -Arguments @('--version') -AllowFailure
        $match = [regex]::Match(($result.Output -join ' '), 'cmake version (?<version>\d+(?:\.\d+)+)')
        $tools.Add([PSCustomObject]@{
            Name = 'CMake'; Version = if ($match.Success) { $match.Groups['version'].Value } else { $null }
            Path = (Split-Path -Parent $cmake); Executable = $cmake
        })
    }

    $visualStudio = Find-SzVisualStudio
    if ($visualStudio) { $tools.Add($visualStudio) }
    $windowsSdk = Find-SzWindowsSdk
    if ($windowsSdk) { $tools.Add($windowsSdk) }
    $dxc = Find-SzDxc -Path $DxcPath
    if ($dxc) { $tools.Add($dxc) }
    if ($IncludeOptional) {
        $vcpkg = Find-SzVcpkg
        if ($vcpkg) { $tools.Add($vcpkg) }
    }

    return $tools.ToArray()
}

function Test-SzToolchainRequirements {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory = $true)]$Manifest,
        [Parameter(Mandatory = $true)]$Toolchain,
        [switch]$IncludeOptional,
        [string[]]$AdditionalRequired = @()
    )

    $failures = New-Object System.Collections.Generic.List[string]
    $byName = @{}
    foreach ($tool in @($Toolchain)) { $byName[$tool.Name.ToLowerInvariant()] = $tool }

    foreach ($property in $Manifest.toolchain.PSObject.Properties) {
        $requirement = $property.Value
        $tool = $byName[$property.Name.ToLowerInvariant()]
        if (-not $tool) {
            if ($requirement.required) { $failures.Add("Required tool '$($property.Name)' was not found.") }
            else { Write-SzLog -Level WARN -Message "Optional tool '$($property.Name)' was not found." }
            continue
        }
        if (-not (Test-SzVersionAtLeast -Actual $tool.Version -Minimum $requirement.minimumVersion)) {
            $message = "Tool '$($property.Name)' version '$($tool.Version)' is older than required '$($requirement.minimumVersion)'."
            if ($requirement.required) { $failures.Add($message) } else { Write-SzLog -Level WARN -Message $message }
        }
        else {
            Write-SzLog -Level INFO -Message "Tool '$($property.Name)' $($tool.Version): $($tool.Path)"
        }
    }

    foreach ($name in $AdditionalRequired) {
        if (-not $byName.ContainsKey($name.ToLowerInvariant())) {
            $failures.Add("This build additionally requires '$name'.")
        }
    }

    if ($failures.Count -gt 0) {
        throw ("Toolchain validation failed:`n - " + ($failures -join "`n - "))
    }
}

function Get-SzSubmoduleHead {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory = $true)][string]$RepositoryPath,
        [Parameter(Mandatory = $true)][string]$RelativePath
    )
    $path = Join-Path $RepositoryPath $RelativePath
    if (-not (Test-Path -LiteralPath $path -PathType Container)) { return $null }
    return Get-SzGitHead -RepositoryPath $path
}

function Test-SzSubmodules {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory = $true)][string]$RepositoryPath,
        [Parameter(Mandatory = $true)]$Dependency
    )

    $results = New-Object System.Collections.Generic.List[object]
    foreach ($submodule in @($Dependency.submodules)) {
        $path = Join-Path $RepositoryPath $submodule.path
        $head = Get-SzSubmoduleHead -RepositoryPath $RepositoryPath -RelativePath $submodule.path
        $initialized = $null -ne $head
        $matches = $initialized -and ($head -eq $submodule.commit.ToLowerInvariant())
        $dirty = $false
        if ($initialized) {
            $dirty = @(Get-SzGitDirtyFiles -RepositoryPath $path).Count -gt 0
        }

        $urlMatches = $true
        $gitmodules = Join-Path $RepositoryPath '.gitmodules'
        if (Test-Path -LiteralPath $gitmodules -PathType Leaf) {
            $configured = Invoke-SzGit -RepositoryPath $RepositoryPath -Arguments @('config', '-f', '.gitmodules', '--get', "submodule.$($submodule.path).url") -AllowFailure
            if ($configured.ExitCode -eq 0 -and $configured.Output) {
                $actualUrl = ($configured.Output | Select-Object -Last 1).Trim()
                $urlMatches = ($actualUrl -eq $submodule.url)
            }
        }

        $results.Add([PSCustomObject]@{
            Path = $submodule.path
            Url = $submodule.url
            ExpectedCommit = $submodule.commit
            ActualCommit = $head
            Initialized = $initialized
            Matches = $matches
            Dirty = $dirty
            UrlMatches = $urlMatches
        })
    }
    return $results.ToArray()
}

function Test-SzGitLfs {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory = $true)][string]$RepositoryPath,
        [Parameter(Mandatory = $true)][bool]$Expected
    )

    $attributes = Join-Path $RepositoryPath '.gitattributes'
    $hasAttributes = Test-Path -LiteralPath $attributes -PathType Leaf
    $declaresLfs = $false
    if ($hasAttributes) {
        $declaresLfs = [bool](Select-String -LiteralPath $attributes -Pattern 'filter\s*=\s*lfs' -Quiet -ErrorAction SilentlyContinue)
    }

    $pointerFiles = @()
    $pointerResult = Invoke-SzGit -RepositoryPath $RepositoryPath -Arguments @('grep', '-Il', '^version https://git-lfs.github.com/spec/v1$') -AllowFailure
    if ($pointerResult.ExitCode -eq 0) {
        $pointerFiles = @($pointerResult.Output | Where-Object { -not [string]::IsNullOrWhiteSpace($_) })
    }

    return [PSCustomObject]@{
        Expected = $Expected
        Declared = $declaresLfs
        PointerCount = $pointerFiles.Count
        Matches = ($Expected -eq $declaresLfs) -and ($Expected -or $pointerFiles.Count -eq 0)
    }
}

function Get-SzCheckoutState {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory = $true)][string]$RepositoryPath,
        [Parameter(Mandatory = $true)]$Dependency
    )

    if (-not (Test-Path -LiteralPath $RepositoryPath -PathType Container)) {
        return [PSCustomObject]@{ Exists = $false; IsGit = $false; Head = $null; Clean = $false; DirtyFiles = @(); Submodules = @(); Lfs = $null }
    }
    $head = Get-SzGitHead -RepositoryPath $RepositoryPath
    $isGit = $null -ne $head
    $dirtyFiles = @()
    if ($isGit) { $dirtyFiles = @(Get-SzGitDirtyFiles -RepositoryPath $RepositoryPath) }

    return [PSCustomObject]@{
        Exists = $true
        IsGit = $isGit
        Head = $head
        Clean = ($dirtyFiles.Count -eq 0)
        DirtyFiles = $dirtyFiles
        Submodules = if ($isGit) { @(Test-SzSubmodules -RepositoryPath $RepositoryPath -Dependency $Dependency) } else { @() }
        Lfs = if ($isGit) { Test-SzGitLfs -RepositoryPath $RepositoryPath -Expected ([bool]$Dependency.gitLfs) } else { $null }
    }
}

function Assert-SzRepositoryClean {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory = $true)][string]$RepositoryPath,
        [string]$Label = 'Repository'
    )
    $dirty = @(Get-SzGitDirtyFiles -RepositoryPath $RepositoryPath)
    if ($dirty.Count -gt 0) {
        $preview = ($dirty | Select-Object -First 20) -join '; '
        throw "$Label '$RepositoryPath' has uncommitted or untracked changes: $preview"
    }
}

function Sync-SzLicenseFiles {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory = $true)][string]$RepositoryPath,
        [Parameter(Mandatory = $true)][string]$LicensesRoot,
        [Parameter(Mandatory = $true)]$Dependency
    )

    $results = New-Object System.Collections.Generic.List[object]
    foreach ($license in @($Dependency.licenses)) {
        $source = Resolve-SzPath -BasePath $RepositoryPath -Path $license.sourcePath
        $destination = Resolve-SzPath -BasePath $LicensesRoot -Path $license.destinationPath
        if (-not (Test-Path -LiteralPath $source -PathType Leaf)) {
            throw "Upstream license file is missing: $source"
        }
        $sourceHash = (Get-FileHash -Algorithm SHA256 -LiteralPath $source).Hash.ToLowerInvariant()
        if ($sourceHash -ne $license.sha256.ToLowerInvariant()) {
            throw "Upstream license hash mismatch for '$($license.sourcePath)': expected $($license.sha256), got $sourceHash."
        }

        $destinationParent = Split-Path -Parent $destination
        New-Item -ItemType Directory -Force -Path $destinationParent | Out-Null
        $destinationHash = if (Test-Path -LiteralPath $destination -PathType Leaf) {
            (Get-FileHash -Algorithm SHA256 -LiteralPath $destination).Hash.ToLowerInvariant()
        }
        else { $null }
        if ($destinationHash -ne $sourceHash) {
            Copy-Item -LiteralPath $source -Destination $destination -Force
            Write-SzLog -Level INFO -Message "Copied exact upstream license '$($license.sourcePath)' to '$destination'."
        }
        else {
            Write-SzLog -Level INFO -Message "License is already exact: '$destination'."
        }
        $results.Add([PSCustomObject]@{
            Dependency = $Dependency.name
            SourcePath = $license.sourcePath
            DestinationPath = $destination
            SHA256 = $sourceHash
            Matches = $true
        })
    }
    return $results.ToArray()
}

function Test-SzLicenseFiles {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory = $true)][string]$RepositoryPath,
        [Parameter(Mandatory = $true)][string]$LicensesRoot,
        [Parameter(Mandatory = $true)]$Dependency
    )

    $results = New-Object System.Collections.Generic.List[object]
    foreach ($license in @($Dependency.licenses)) {
        $source = Resolve-SzPath -BasePath $RepositoryPath -Path $license.sourcePath
        $destination = Resolve-SzPath -BasePath $LicensesRoot -Path $license.destinationPath
        $sourceHash = if (Test-Path -LiteralPath $source -PathType Leaf) {
            (Get-FileHash -Algorithm SHA256 -LiteralPath $source).Hash.ToLowerInvariant()
        }
        else { $null }
        $destinationHash = if (Test-Path -LiteralPath $destination -PathType Leaf) {
            (Get-FileHash -Algorithm SHA256 -LiteralPath $destination).Hash.ToLowerInvariant()
        }
        else { $null }
        $results.Add([PSCustomObject]@{
            Dependency = $Dependency.name
            SourcePath = $license.sourcePath
            DestinationPath = $destination
            ExpectedSHA256 = $license.sha256
            SourceSHA256 = $sourceHash
            DestinationSHA256 = $destinationHash
            Matches = ($sourceHash -eq $license.sha256.ToLowerInvariant() -and $destinationHash -eq $license.sha256.ToLowerInvariant())
        })
    }
    return $results.ToArray()
}

function Ensure-SzSubmoduleCommit {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory = $true)][string]$RepositoryPath,
        [Parameter(Mandatory = $true)]$Submodule
    )

    $path = Join-Path $RepositoryPath $Submodule.path
    New-Item -ItemType Directory -Force -Path $path | Out-Null
    if (-not (Test-Path -LiteralPath (Join-Path $path '.git'))) {
        Invoke-SzGit -RepositoryPath $RepositoryPath -Arguments @('submodule', 'update', '--init', '--recursive', $Submodule.path) | Out-Null
    }

    $head = Get-SzGitHead -RepositoryPath $path
    if ($head -ne $Submodule.commit.ToLowerInvariant()) {
        $fetch = Invoke-SzGit -RepositoryPath $path -Arguments @('fetch', '--no-tags', 'origin', $Submodule.commit) -AllowFailure
        if ($fetch.ExitCode -ne 0) {
            Invoke-SzGit -RepositoryPath $RepositoryPath -Arguments @('submodule', 'update', '--init', '--recursive', $Submodule.path) | Out-Null
            $head = Get-SzGitHead -RepositoryPath $path
        }
    }
    if ($head -ne $Submodule.commit.ToLowerInvariant()) {
        Invoke-SzGit -RepositoryPath $path -Arguments @('checkout', '--detach', $Submodule.commit) | Out-Null
    }
    $head = Get-SzGitHead -RepositoryPath $path
    if ($head -ne $Submodule.commit.ToLowerInvariant()) {
        throw "Submodule '$($Submodule.path)' is at '$head'; expected '$($Submodule.commit)'."
    }
    Assert-SzRepositoryClean -RepositoryPath $path -Label "Submodule '$($Submodule.path)'"
}

function Ensure-SzExactCheckout {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory = $true)][string]$RepositoryPath,
        [Parameter(Mandatory = $true)]$Dependency
    )

    if (-not (Test-Path -LiteralPath $RepositoryPath -PathType Container)) {
        New-Item -ItemType Directory -Force -Path $RepositoryPath | Out-Null
        Invoke-SzGit -RepositoryPath $RepositoryPath -Arguments @('init') | Out-Null
        Invoke-SzGit -RepositoryPath $RepositoryPath -Arguments @('remote', 'add', 'origin', $Dependency.url) | Out-Null
    }
    else {
        $head = Get-SzGitHead -RepositoryPath $RepositoryPath
        if (-not $head) {
            throw "Destination '$RepositoryPath' exists but is not a Git checkout. Move it aside; the script will not delete user data."
        }
        Assert-SzRepositoryClean -RepositoryPath $RepositoryPath -Label "Existing checkout '$($Dependency.name)'"
        $remote = Invoke-SzGit -RepositoryPath $RepositoryPath -Arguments @('remote', 'get-url', 'origin') -AllowFailure
        if ($remote.ExitCode -ne 0) {
            Invoke-SzGit -RepositoryPath $RepositoryPath -Arguments @('remote', 'add', 'origin', $Dependency.url) | Out-Null
        }
        else {
            $actual = ($remote.Output | Select-Object -Last 1).Trim()
            if ($actual -ne $Dependency.url) {
                throw "Existing checkout '$($Dependency.name)' has origin '$actual', expected '$($Dependency.url)'."
            }
        }
    }

    Invoke-SzGit -RepositoryPath $RepositoryPath -Arguments @('config', 'remote.origin.tagOpt', '--no-tags') | Out-Null
    Write-SzLog -Level STEP -Message "Fetching immutable commit $($Dependency.pinnedCommit) for $($Dependency.name)."
    $fetch = Invoke-SzGit -RepositoryPath $RepositoryPath -Arguments @('fetch', '--no-tags', '--depth', '1', 'origin', $Dependency.pinnedCommit) -AllowFailure
    if ($fetch.ExitCode -ne 0) {
        Invoke-SzGit -RepositoryPath $RepositoryPath -Arguments @('fetch', '--no-tags', 'origin') | Out-Null
    }

    $head = Get-SzGitHead -RepositoryPath $RepositoryPath
    if ($head -ne $Dependency.pinnedCommit.ToLowerInvariant()) {
        Invoke-SzGit -RepositoryPath $RepositoryPath -Arguments @('checkout', '--detach', $Dependency.pinnedCommit) | Out-Null
    }
    $head = Get-SzGitHead -RepositoryPath $RepositoryPath
    if ($head -ne $Dependency.pinnedCommit.ToLowerInvariant()) {
        throw "Checkout '$($Dependency.name)' is at '$head'; expected '$($Dependency.pinnedCommit)'."
    }

    if ($Dependency.releaseTag) {
        $tag = $Dependency.releaseTag
        $tagCommit = $Dependency.releaseTagCommit.ToLowerInvariant()
        $tagResult = Invoke-SzGit -RepositoryPath $RepositoryPath -Arguments @('rev-parse', "refs/tags/$tag^{commit}") -AllowFailure
        if ($tagResult.ExitCode -ne 0 -or -not $tagResult.Output) {
            Invoke-SzGit -RepositoryPath $RepositoryPath -Arguments @('fetch', '--no-tags', 'origin', "refs/tags/$tag:refs/tags/$tag") | Out-Null
            $tagResult = Invoke-SzGit -RepositoryPath $RepositoryPath -Arguments @('rev-parse', "refs/tags/$tag^{commit}") -AllowFailure
        }
        if ($tagResult.ExitCode -ne 0 -or (($tagResult.Output | Select-Object -Last 1).Trim().ToLowerInvariant() -ne $tagCommit)) {
            throw "Release tag '$tag' for '$($Dependency.name)' does not resolve to '$tagCommit'."
        }
    }

    if (@($Dependency.submodules).Count -gt 0) {
        Invoke-SzGit -RepositoryPath $RepositoryPath -Arguments @('submodule', 'sync', '--recursive') | Out-Null
        foreach ($submodule in @($Dependency.submodules)) {
            Write-SzLog -Level STEP -Message "Pinning submodule '$($submodule.path)' to $($submodule.commit)."
            Ensure-SzSubmoduleCommit -RepositoryPath $RepositoryPath -Submodule $submodule
        }
    }

    Assert-SzRepositoryClean -RepositoryPath $RepositoryPath -Label "Checkout '$($Dependency.name)'"
}

Export-ModuleMember -Function @(
    'Get-SzRepositoryRoot', 'Get-SzDefaultManifestPath', 'Open-SzLog', 'Write-SzLog',
    'Read-SzManifest', 'Assert-SzSafeRelativePath', 'Resolve-SzPath', 'Resolve-SzThirdPartyRoot',
    'Get-SzDependency', 'Invoke-SzProcess', 'Get-SzCommandPath', 'Invoke-SzGit', 'Get-SzGitHead',
    'Get-SzGitDirtyFiles', 'Test-SzVersionAtLeast', 'Find-SzVisualStudio', 'Find-SzWindowsSdk',
    'Find-SzDxc', 'Find-SzVcpkg', 'Get-SzToolchain', 'Test-SzToolchainRequirements',
    'Get-SzSubmoduleHead', 'Test-SzSubmodules', 'Test-SzGitLfs', 'Get-SzCheckoutState',
    'Assert-SzRepositoryClean', 'Sync-SzLicenseFiles', 'Test-SzLicenseFiles',
    'Ensure-SzSubmoduleCommit', 'Ensure-SzExactCheckout'
)
