@echo off
setlocal
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 (
    echo [ERROR] Failed to initialize Visual Studio 2022 Build Tools.
    exit /b 1
)
cd /d "%~dp0"
if not exist build mkdir build
cmake -B build -G "NMake Makefiles" -DCMAKE_BUILD_TYPE=Release
if errorlevel 1 exit /b 1
cmake --build build
if errorlevel 1 exit /b 1
copy /Y build\DeskGlass.exe DeskGlass.exe >nul
echo.
echo [OK] Build complete: %~dp0DeskGlass.exe
endlocal
