@echo off
setlocal
pushd "%~dp0"
if not exist "..\..\Library\Scripts" mkdir "..\..\Library\Scripts"
"%WINDIR%\Microsoft.NET\Framework64\v4.0.30319\csc.exe" /nologo /target:library /out:"..\..\Library\Scripts\GameScripts.dll" *.cs || exit /b 1
for /f "usebackq delims=" %%v in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do call "%%v\VC\Auxiliary\Build\vcvars64.bat"
for %%f in (*.cpp) do (
 cl /nologo /EHsc /MD /LD "%%f" /Fo"..\..\Library\Scripts\%%~nf.obj" /Fe"..\..\Library\Scripts\%%~nf.dll" || exit /b 1
)
popd
