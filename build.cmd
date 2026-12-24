@echo off
setlocal
cd /d "%~dp0"
for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%i"
if not defined VS exit /b 1
call "%VS%\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64 || exit /b 1
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release || exit /b 1
if "%1"=="cable" (
    cmake --build build --target check_cable || exit /b 1
    build\check_cable.exe || exit /b 1
    exit /b 0
)
if not defined CMAKE_BUILD_PARALLEL_LEVEL set CMAKE_BUILD_PARALLEL_LEVEL=2
cmake --build build --target MicEchoCanceller_VST3 check_echo check_panel || exit /b 1
ctest --test-dir build --output-on-failure || exit /b 1
if not exist dist mkdir dist
copy /Y "build\MicEchoCanceller_artefacts\Release\VST3\Mic Echo Canceller.vst3\Contents\x86_64-win\Mic Echo Canceller.vst3" "dist\Mic Echo Canceller.vst3" || exit /b 1
