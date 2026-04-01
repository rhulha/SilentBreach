@echo off
echo Cleaning build artifacts...

if exist "bin" (
    echo Removing bin\
    rmdir /s /q bin
)

if exist "obj" (
    echo Removing obj\
    rmdir /s /q obj
)

echo Clean complete.
