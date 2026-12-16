@echo off
setlocal
set "LAB4_VS="
if not defined VCToolsInstallDir (
    for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "LAB4_VS=%%i"
    if not defined LAB4_VS (
        echo Visual Studio C++ Build Tools were not found. 1>&2
        exit /b 1
    )
)
if defined LAB4_VS call "%LAB4_VS%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1
pushd "%~dp0" || exit /b 1
if not exist build mkdir build
cl /nologo /EHsc /O2 /std:c++17 /utf-8 /W4 src\main.cpp /Fo:build\ /Fe:build\lab4.exe /link windowsapp.lib
set "LAB4_STATUS=%ERRORLEVEL%"
popd
exit /b %LAB4_STATUS%
