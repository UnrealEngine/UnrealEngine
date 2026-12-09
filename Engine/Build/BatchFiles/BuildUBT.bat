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
if not exist ..\Build\BatchFiles\BuildUBT.bat goto Error_BatchFileInWrongLocation

rem ## Verify that dotnet is present
call "%~dp0GetDotnetPath.bat"
if errorlevel 1 goto Error_NoDotnetSDK

rem ## Override temp during this build
set TEMP=%TEMP%\UnrealEngine
set TMP=%TEMP%
if not exist "%TEMP%" mkdir "%TEMP%"

rem ## Properties
set BUILD_RECORD_DIR=..\Intermediate\Build\DotnetDepends\UnrealBuildTool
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

if /I "%2" == "FORCE" goto Build_UnrealBuildTool
rem BuildUAT has checked UnrealBuildTool and prepared its build, in the same run as its own check
if /I "%2" == "PREPARED" goto Build_UnrealBuildTool_Prepared

:Check_UpToDate
if not exist ..\Binaries\DotNET\UnrealBuildTool\UnrealBuildTool.dll goto Build_UnrealBuildTool
if not exist "%DOTNET_DEPENDS%" (
	echo Warning: %DOTNET_DEPENDS% not found, so UnrealBuildTool is built every time
	goto Build_UnrealBuildTool
)
rem Check whether anything UnrealBuildTool is built from has changed since the build records were written, and that its published
rem files are all there. Any exit code but 0, a crash's negative one included, builds. With --prepare, the same run records
rem what that build is about to read, as prepare does below when nothing is checked.
dotnet "%DOTNET_DEPENDS%" check Programs\UnrealBuildTool\UnrealBuildTool.csproj "%BUILD_RECORD_DIR%" ..\Binaries\DotNET\UnrealBuildTool --prepare -p:Configuration=Development -p:Platform=AnyCPU
if errorlevel 1 goto Build_UnrealBuildTool_Prepared
if not errorlevel 0 goto Build_UnrealBuildTool_Prepared
rem echo UnrealBuildTool is up-to-date
set RUNUBT_EXITCODE=0
goto Exit

:Build_UnrealBuildTool
rem Record what the build is about to read, before it reads it, so that the next run finds anything that changes meanwhile.
rem UnrealBuildTool is built either way, so a failure is a warning, and the next run builds it again.
if exist "%DOTNET_DEPENDS%" dotnet "%DOTNET_DEPENDS%" prepare Programs\UnrealBuildTool\UnrealBuildTool.csproj "%BUILD_RECORD_DIR%" -p:Configuration=Development -p:Platform=AnyCPU

:Build_UnrealBuildTool_Prepared
rem The records of the last build would vouch for a build that fails
if exist "%BUILD_RECORD_DIR%" rmdir /s /q "%BUILD_RECORD_DIR%"

echo Building UnrealBuildTool...
dotnet build Programs\UnrealBuildTool\UnrealBuildTool.csproj -c Development -p:Platform=AnyCPU -v %MSBUILD_LOGLEVEL%
if errorlevel 1 goto Error_UBTCompileFailed

echo Publishing UnrealBuildTool...
if exist ..\Binaries\DotNET\UnrealBuildTool del /f /q ..\Binaries\DotNET\UnrealBuildTool\* >nul 2>&1
if not exist ..\Binaries\DotNET\UnrealBuildTool mkdir ..\Binaries\DotNET\UnrealBuildTool >nul 2>&1
dotnet publish Programs\UnrealBuildTool\UnrealBuildTool.csproj -c Development -p:Platform=AnyCPU --output ..\Binaries\DotNET\UnrealBuildTool --no-build -v %MSBUILD_LOGLEVEL%
if errorlevel 1 goto Error_UBTCompileFailed

rem Finish the records with what the build wrote, for the next run to check
if exist "%DOTNET_DEPENDS%" dotnet "%DOTNET_DEPENDS%" complete Programs\UnrealBuildTool\UnrealBuildTool.csproj "%BUILD_RECORD_DIR%"
set RUNUBT_EXITCODE=0

goto Exit


:Error_BatchFileInWrongLocation
echo.
echo BuildUBT ERROR: The batch file does not appear to be located in the /Engine/Build/BatchFiles directory.  This script must be run from within that directory.
echo.
set RUNUBT_EXITCODE=1
goto Exit

:Error_NoDotnetSDK
echo.
echo RunUBT ERROR: Unable to find a install of Dotnet SDK.  Please make sure you have it installed and that `dotnet` is a globally available command.
echo.
set RUNUBT_EXITCODE=1
goto Exit

:Error_UBTCompileFailed
echo.
echo RunUBT ERROR: UnrealBuildTool failed to compile.
echo.
set RUNUBT_EXITCODE=1
goto Exit

:Exit
rem ## Restore original CWD in case we change it
popd
exit /B %RUNUBT_EXITCODE%
