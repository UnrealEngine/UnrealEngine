@echo off
setlocal

set SCRIPT_DIR=%~dp0
set UE_ROOT=%SCRIPT_DIR%..\..\..\..

echo Building WebTestsServer...
call "%UE_ROOT%\Engine\Build\BatchFiles\Build.bat" WebTestsServer Win64 Development
if %ERRORLEVEL% neq 0 (
    echo Build failed.
    exit /b %ERRORLEVEL%
)

echo Starting WebTestsServer...
"%UE_ROOT%\Engine\Binaries\Win64\WebTestsServer.exe" -log -NOLOGTIMES
