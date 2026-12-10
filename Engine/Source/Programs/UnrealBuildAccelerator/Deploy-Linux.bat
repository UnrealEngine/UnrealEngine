@echo off
REM Copyright Epic Games, Inc. All Rights Reserved.
REM Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

setlocal

set config=Shipping

if "%~1"=="" goto noconfig
set config=%1
:noconfig

set options=""
if /I not "%config%"=="debug" goto nooptions
set options="-enabletsan"
:nooptions

for %%I in ("%~dp0..\..\..\..") do set EngineRoot=%%~fI
set ProjectArgument=
if exist "%EngineRoot%\Engine\Build\BatchFiles\RunUBT.bat" goto foundengine
if not defined UBA_ENGINE_ROOT (
	echo UBA_ENGINE_ROOT must be set to the directory that contains Engine\
	exit /b 1
)
set EngineRoot=%UBA_ENGINE_ROOT%
set ProjectArgument=-Project="%~dp0Uba.uproject"
if not exist "%EngineRoot%\Engine\Build\BatchFiles\RunUBT.bat" (
	echo "%EngineRoot%\Engine\Build\BatchFiles\RunUBT.bat" not found
	exit /b 1
)
:foundengine

echo.
echo === Building Targets ===
call "%EngineRoot%\Engine\Build\BatchFiles\RunUBT.bat" %ProjectArgument% -NoUba -NoUbaLocal -NoSNDBS -NoXGE -novfs ^
	-Target="UbaAgent Linux %config% %options%" ^
	-Target="UbaCli Linux %config% %options%" ^
	-Target="UbaDetours Linux %config%" ^
	-Target="UbaHost Linux %config%" ^
	-Target="UbaTest Linux %config% %options%" ^
	-Target="UbaTestApp Linux %config%" ^
	-Target="UbaCacheService Linux %config%" ^
	-Target="UbaCoordinatorHorde Linux %config% %options%"

if %ERRORLEVEL% NEQ 0 exit /b %ERRORLEVEL%

if defined ProjectArgument goto end

echo.
echo === Reconciling artifacts ===
pushd "%EngineRoot%"
p4 reconcile Engine/Binaries/Linux/UnrealBuildAccelerator/...
popd

:end
endlocal

exit /b 0
