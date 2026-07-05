@echo off
echo Running DirectXFPS in debug mode...
echo.

if not exist "bin\Debug\DirectXFPS.exe" (
    echo Error: Executable not found at bin\Debug\DirectXFPS.exe
    echo Run build.bat first
    pause
    exit /b 1
)

bin\Debug\DirectXFPS.exe 2>&1
set exitcode=%errorlevel%

echo.
echo Application exited with code: %exitcode%
if %exitcode% neq 0 (
    echo ERROR: Application crashed or exited with error
)

rem pause
