@rem Copyright Epic Games, Inc. All Rights Reserved.
@rem Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

@echo off
setlocal enabledelayedexpansion

where /q go.exe || echo Could not find 'go.exe' on the path. Have you installed go?. && exit /b 1

set SCRIPT_DIR=%~dp0

rem Point GOWORK at this module's workspace file so "go run" resolves the build
rem command package and its shared packages without changing the working
rem directory. %~dp0 is an absolute path with a trailing backslash, which GOWORK
rem requires.
set GOWORK=%SCRIPT_DIR%go.work
go run epicgames.com/epicclang/Scripts/cmd/build %*
if %errorlevel% neq 0 goto error

exit /b 0

:error
echo Error building
exit /b 1
