@echo off

rem ## Unreal Engine AutomationTool build script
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
if not exist ..\Build\BatchFiles\BuildUAT.bat goto Error_BatchFileInWrongLocation

rem ## Verify that dotnet is present
call "%~dp0GetDotnetPath.bat"
if errorlevel 1 goto Error_NoDotnetSDK

rem ## Override temp during this build
set TEMP=%TEMP%\UnrealEngine
set TMP=%TEMP%
if not exist "%TEMP%" mkdir "%TEMP%"

rem ## Properties
set BUILD_RECORD_DIR=..\Intermediate\Build\DotnetDepends\AutomationTool
set DOTNET_DEPENDS=..\Binaries\DotNET\DotnetDepends\DotnetDepends.dll
rem Each dotnet command below passes -p:Platform=AnyCPU. A developer command prompt sets Platform=x64, which MSBuild reads as a
rem property, so a build from one would otherwise be unoptimized, and the build records would see each change of prompt.

rem ## Command line arguments
set MSBUILD_LOGLEVEL=%1
if not defined %MSBUILD_LOGLEVEL set MSBUILD_LOGLEVEL=quiet

rem Ensure intermediate directory exists, one level at a time. A nested mkdir tries to create every folder from the top
rem of the path and gives up if one fails with anything but "already exists", as a container's bind-mounted workspace root does.
if not exist ..\Intermediate mkdir ..\Intermediate >nul 2>&1
if not exist ..\Intermediate\Build mkdir ..\Intermediate\Build >nul 2>&1

if /I "%2" == "FORCE" goto Build_AutomationTool

:Check_UpToDate
if not exist ..\Binaries\DotNET\AutomationTool\AutomationTool.dll goto Build_AutomationTool
if not exist ..\Binaries\DotNET\UnrealBuildTool\UnrealBuildTool.dll goto Build_AutomationTool
if not exist "%DOTNET_DEPENDS%" (
	echo Warning: %DOTNET_DEPENDS% not found, so AutomationTool is built every time
	goto Build_AutomationTool
)
rem Check whether anything AutomationTool is built from has changed since the build records were written, and that its published
rem files are all there. The records cover every project AutomationTool builds from, UnrealBuildTool's included, since
rem UnrealBuildTool is only checked when this finds a change. Any exit code but 0, a crash's negative one included, builds.
rem With --prepare, the same run records what that build is about to read, as prepare does below when nothing is checked.
rem With --also, a run that finds AutomationTool out of date checks UnrealBuildTool too, and prepares its build from the same
rem evaluation: 1 means only AutomationTool is out of date, 2 that both are, and anything else that UnrealBuildTool is left
rem to check itself.
dotnet "%DOTNET_DEPENDS%" check Programs\AutomationTool\AutomationTool\AutomationTool.csproj "%BUILD_RECORD_DIR%" ..\Binaries\DotNET\AutomationTool --prepare -p:Configuration=Development -p:Platform=AnyCPU --also Programs\UnrealBuildTool\UnrealBuildTool.csproj ..\Intermediate\Build\DotnetDepends\UnrealBuildTool ..\Binaries\DotNET\UnrealBuildTool
if errorlevel 3 goto Build_AutomationTool_Prepared
if errorlevel 2 goto Build_Both_Prepared
if errorlevel 1 goto Build_AutomationTool_Itself
if not errorlevel 0 goto Build_AutomationTool_Prepared
echo AutomationTool is up-to-date
set RUNUAT_EXITCODE=0
goto Exit

:Build_AutomationTool
rem Record what the build is about to read, before it reads it, so that the next run finds anything that changes meanwhile.
rem AutomationTool is built either way, so a failure is a warning, and the next run builds it again.
if exist "%DOTNET_DEPENDS%" dotnet "%DOTNET_DEPENDS%" prepare Programs\AutomationTool\AutomationTool\AutomationTool.csproj "%BUILD_RECORD_DIR%" -p:Configuration=Development -p:Platform=AnyCPU

:Build_AutomationTool_Prepared
rem Everything UnrealBuildTool builds from is among AutomationTool's files, so it only needs checking when AutomationTool is out of date
rem Forward the arguments when building UBT
call "%~dp0\BuildUBT.bat" %*
if errorlevel 1 goto Error_UBTCompileFailed
goto Build_AutomationTool_Itself

:Build_Both_Prepared
rem The check above found UnrealBuildTool out of date too, and prepared its build
call "%~dp0\BuildUBT.bat" %MSBUILD_LOGLEVEL% PREPARED
if errorlevel 1 goto Error_UBTCompileFailed

:Build_AutomationTool_Itself
rem The records of the last build would vouch for a build that fails
if exist "%BUILD_RECORD_DIR%" rmdir /s /q "%BUILD_RECORD_DIR%"

echo Building AutomationTool...
dotnet build Programs\AutomationTool\AutomationTool\AutomationTool.csproj -c Development -p:Platform=AnyCPU -v %MSBUILD_LOGLEVEL%
if errorlevel 1 goto Error_UATCompileFailed

echo Publishing AutomationTool...
if exist ..\Binaries\DotNET\AutomationTool del /f /q ..\Binaries\DotNET\AutomationTool\* >nul 2>&1
if not exist ..\Binaries\DotNET\AutomationTool mkdir ..\Binaries\DotNET\AutomationTool >nul 2>&1
dotnet publish Programs\AutomationTool\AutomationTool\AutomationTool.csproj -c Development -p:Platform=AnyCPU --output ..\Binaries\DotNET\AutomationTool --no-build -v %MSBUILD_LOGLEVEL%
if errorlevel 1 goto Error_UATCompileFailed

rem Finish the records with what the build wrote, for the next run to check
if exist "%DOTNET_DEPENDS%" dotnet "%DOTNET_DEPENDS%" complete Programs\AutomationTool\AutomationTool\AutomationTool.csproj "%BUILD_RECORD_DIR%"
set RUNUAT_EXITCODE=0

goto Exit


:Error_BatchFileInWrongLocation
echo.
echo BuildUAT ERROR: The batch file does not appear to be located in the /Engine/Build/BatchFiles directory.  This script must be run from within that directory.
echo.
set RUNUAT_EXITCODE=1
goto Exit

:Error_NoDotnetSDK
echo.
echo RunUBT ERROR: Unable to find a install of Dotnet SDK.  Please make sure you have it installed and that `dotnet` is a globally available command.
echo.
set RUNUAT_EXITCODE=1
goto Exit

:Error_UATCompileFailed
echo.
echo RunUAT ERROR: AutomationTool failed to compile.
echo.
set RUNUAT_EXITCODE=1
goto Exit

:Error_UBTCompileFailed
set RUNUAT_EXITCODE=1
goto Exit

:Exit
rem ## Restore original CWD in case we change it
popd
exit /B %RUNUAT_EXITCODE%
