@echo off
setlocal EnableExtensions

rem SzEngine Next immutable third-party dependency setup.
rem Usage: SetupDependencies.bat [ThirdPartyRoot]
rem The root may also be supplied through SZ_THIRDPARTY_ROOT.

set "SCRIPT_DIR=%~dp0"
set "REPO_ROOT=%SCRIPT_DIR%.."
set "DEPENDENCY_ROOT=%SZ_THIRDPARTY_ROOT%"
if not "%~1"=="" set "DEPENDENCY_ROOT=%~1"

if "%DEPENDENCY_ROOT%"=="" (
    echo [setup] Using the repository default ThirdParty root.
) else (
    echo [setup] Using ThirdParty root: %DEPENDENCY_ROOT%
)

where powershell.exe >nul 2>nul
if errorlevel 1 (
    echo [setup][ERROR] Windows PowerShell was not found on PATH.
    exit /b 1
)

echo [setup] 1/3 Downloading and pinning dependency checkouts...
powershell.exe -NoLogo -NoProfile -ExecutionPolicy Bypass -File "%SCRIPT_DIR%DownloadDependencies.ps1%" -ThirdPartyRoot "%DEPENDENCY_ROOT%"
if errorlevel 1 (
    echo [setup][ERROR] DownloadDependencies.ps1 failed. See build\ThirdPartyLogs\DownloadDependencies.log.
    exit /b %errorlevel%
)

echo [setup] 2/3 Verifying commits, submodules, LFS state, licenses, and toolchain...
powershell.exe -NoLogo -NoProfile -ExecutionPolicy Bypass -File "%SCRIPT_DIR%VerifyDependencies.ps1%" -ThirdPartyRoot "%DEPENDENCY_ROOT%"
if errorlevel 1 (
    echo [setup][ERROR] VerifyDependencies.ps1 failed. See build\ThirdPartyLogs\VerifyDependencies.log.
    exit /b %errorlevel%
)

if /I "%SZ_SETUP_SKIP_BUILD%"=="1" (
    echo [setup] 3/3 Build skipped because SZ_SETUP_SKIP_BUILD=1.
    echo [setup] Complete. Verification report: build\ThirdPartyLogs\DependencyVerification.json
    exit /b 0
)

echo [setup] 3/3 Building pinned dependency SDKs...
powershell.exe -NoLogo -NoProfile -ExecutionPolicy Bypass -File "%SCRIPT_DIR%BuildDependencies.ps1%" -ThirdPartyRoot "%DEPENDENCY_ROOT%"
if errorlevel 1 (
    echo [setup][ERROR] BuildDependencies.ps1 failed. See build\ThirdPartyLogs\BuildDependencies.log.
    exit /b %errorlevel%
)

echo [setup] Complete. Verification report: build\ThirdPartyLogs\DependencyVerification.json
echo [setup] Build report: build\ThirdPartyLogs\DependencyBuild.json
exit /b 0
