@echo off
rem Runs a command inside the MSVC x64 developer environment, with VS's own Ninja on PATH.
rem   tools\vsenv.bat cmake -S ... -B ... -G Ninja
rem The GS library (external/kzgs) must be built with Ninja: under the Visual Studio generator its
rem C++-only forced include also reaches its C files.
setlocal
for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSROOT=%%i"
if not defined VSROOT (echo vsenv: no Visual Studio with the x64 C++ tools found & exit /b 1)
call "%VSROOT%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set "PATH=%VSROOT%\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;%PATH%"
%*
