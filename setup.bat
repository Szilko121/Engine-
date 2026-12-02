@echo off
setlocal

echo ========================================
echo   SzEngine Next - Windows Build
echo ========================================

where cmake >nul 2>&1
if errorlevel 1 (
    echo [ERROR] CMake not found. Install CMake and add it to PATH.
    goto :failed
)

pushd "%~dp0" || goto :failed

echo [1/3] Configuring SzEngine Next...
cmake -S editor -B build/vs2022 -G "Visual Studio 17 2022" -A x64 -DFETCHCONTENT_SOURCE_DIR_GLFW="%CD%\build\_deps\glfw-src" -DFETCHCONTENT_SOURCE_DIR_GLM="%CD%\build\_deps\glm-src" -DFETCHCONTENT_UPDATES_DISCONNECTED=ON
if errorlevel 1 (
    echo [ERROR] Configuration failed. Check that Visual Studio 2022 includes Desktop development with C++ and a Windows SDK.
    goto :failed_in_project
)

echo [2/3] Building SzEngine Next ^(Release^)...
cmake --build build/vs2022 --config Release --target SzEditorApp
if errorlevel 1 (
    echo [ERROR] Build failed.
    goto :failed_in_project
)

echo Preparing GI Window Room materials on first run...
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0tools\PrepareGIWindowRoom.ps1"
if errorlevel 1 echo [WARNING] GI Room textures unavailable. Rerun tools\PrepareGIWindowRoom.ps1 before opening the demo.

echo Preparing Reflection Room materials on first run...
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0tools\PrepareReflectionRoom.ps1"
if errorlevel 1 echo [WARNING] Reflection Room textures unavailable. Rerun tools\PrepareReflectionRoom.ps1 before opening the demo.

echo [3/3] Launching SzEngine Next...
if not exist "build\vs2022\bin\Release\SzEngine Next.exe" (
    echo [ERROR] SzEngine Next.exe was not found after the build.
    goto :failed_in_project
)
start "" "build\vs2022\bin\Release\SzEngine Next.exe" --gta-demo
if errorlevel 1 (
    echo [ERROR] Could not launch SzEngine Next.
    goto :failed_in_project
)

popd
exit /b 0

:failed_in_project
popd
:failed
pause
exit /b 1
