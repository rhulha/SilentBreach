@echo off
setlocal
for %%C in (Release Debug) do (
    if exist "%~dp0bin\%%C\LevelEditor.exe" (
        pushd "%~dp0bin\%%C" || exit /b 1
        "%~dp0bin\%%C\LevelEditor.exe" %*
        goto finished
    )
)
echo LevelEditor.exe was not found. Run build-release.bat or build.bat first.
pause
exit /b 1

:finished
set "result=%errorlevel%"
popd
exit /b %result%
