@echo off
setlocal enabledelayedexpansion

echo Building DirectXFPS (Release)...
echo.

REM Find Visual Studio 2022 installation
for /f "usebackq tokens=*" %%i in (`"C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe" -latest -property installationPath`) do set VS_PATH=%%i

if not defined VS_PATH (
    echo Error: Visual Studio 2022 not found
    pause
    exit /b 1
)

echo Using Visual Studio at: !VS_PATH!
echo.

REM Set up Visual Studio environment
call "!VS_PATH!\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1

if errorlevel 1 (
    echo Error: Failed to set up Visual Studio environment
    pause
    exit /b 1
)

REM Create build directory if needed
if not exist "bin" mkdir bin
if not exist "obj" mkdir obj

REM Build the project
echo Compiling Release build...
msbuild DirectXFPS.vcxproj /p:Configuration=Release /p:Platform=x64 /m

if errorlevel 1 (
    echo.
    echo Build FAILED
    pause
    exit /b 1
)

echo.
echo Build SUCCEEDED!
echo.
echo Executable: bin\Release\DirectXFPS.exe
echo.

REM Ask to run
set /p RUN="Run now? (y/n) "
if /i "!RUN!"=="y" (
    echo.
    bin\Release\DirectXFPS.exe
)

endlocal
