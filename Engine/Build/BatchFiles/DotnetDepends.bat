@echo off

rem ## Unreal Engine UnrealBuildTool build script
rem ## Copyright Epic Games, Inc. All Rights Reserved.
rem ## Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
rem ##
rem ## This script is expecting to exist in the Engine/Build/BatchFiles directory.  It will not work correctly
rem ## if you copy it to a different location and run it.

setlocal

rem ## First, make sure the batch file exists in the folder we expect it to.  This is necessary in order to
rem ## verify that our relative path to the /Engine/Source directory is correct
if not exist "%~dp0..\..\Source" goto Error_BatchFileInWrongLocation

rem ## Change the CWD to /Engine/Source.
pushd "%~dp0..\..\Source"
if not exist ..\Build\BatchFiles\DotnetDepends.bat goto Error_DependsFailed

rem ## Verify that dotnet is present
call "%~dp0GetDotnetPath.bat"
if errorlevel 1 goto Error_DependsFailed

set SLN=%1
set DEPENDS_FILE=%2
set MSBUILD_LOGLEVEL=%3
if not defined %MSBUILD_LOGLEVEL set MSBUILD_LOGLEVEL=quiet

rem Check to see if the files in the solution have changed
dotnet msbuild Programs\Shared\UnrealEngine.CSharp.targets -t:ScanSolution -p:UnrealDependsSolution="%SLN%" -p:UnrealDependsFile="%DEPENDS_FILE%" -noLogo -v:%MSBUILD_LOGLEVEL%
if errorlevel 1 goto Error_DependsFailed

set DEPENDS_EXITCODE=0
goto Exit

:Error_DependsFailed
set DEPENDS_EXITCODE=1
goto Exit

:Exit
exit /B %DEPENDS_EXITCODE%
