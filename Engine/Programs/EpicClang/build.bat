@rem Copyright Epic Games, Inc. All Rights Reserved.

@echo off
setlocal enabledelayedexpansion

where /q go.exe || echo Cound not find 'go.exe' on the path. Have you installed go?. && exit /b 1

set SCRIPT_DIR=%~dp0

go run %SCRIPT_DIR%/build.go %*
if %errorlevel% neq 0 goto error

exit /b 0

:error
echo Error building
exit /b 1
