@rem Copyright Epic Games, Inc. All Rights Reserved.
@echo off

rem Builds the Windows ARM64 openxr_loader from source. Needs the MSVC ARM64 tools.
rem x64 is not built here - it uses the prebuilt loader from OpenXR.Loader.<version>.nupkg.
rem
rem Unzip the sdk release into:
rem Engine\Source\ThirdParty\OpenXR\loader\BuildForUE\OpenXR-SDK-release-1.1.60\OpenXR-SDK-release-1.1.60
rem
rem Patch src\loader\CMakeLists.txt: add "AND (BUILD_TESTS OR BUILD_CONFORMANCE_TESTS)" to the
rem post-build DLL-copy block, or xcopy fails when tests are off.

rem Capture an ESC character so we can emit ANSI color codes
for /f %%a in ('echo prompt $E ^| cmd') do set "ESC=%%a"

set VERSION=1.1.60

set ENGINE_ROOT=%~dp0..\..\..\..\..\..
set THIRDPARTY_ROOT=%ENGINE_ROOT%\Source\ThirdParty
set LOADER_ROOT=%THIRDPARTY_ROOT%\OpenXR\loader
set TARGET_LIB_SOURCE_PATH=%LOADER_ROOT%\BuildForUE\OpenXR-SDK-release-%VERSION%\OpenXR-SDK-release-%VERSION%

rem Common CMake arguments, we only want to build the loader
set CMAKE_COMMON_ARGUMENTS=-DBUILD_TESTS=OFF -DBUILD_CONFORMANCE_TESTS=OFF -DDYNAMIC_LOADER=ON

rem Win64 arm64 builds
call "%ENGINE_ROOT%\Build\BatchFiles\RunUAT.bat" BuildCMakeLib -TargetPlatform=Win64 -TargetArchitecture=ARM64 -TargetLib=openxr_loader -TargetLibVersion=%VERSION% -TargetConfigs=Debug -TargetLibSourcePath=%TARGET_LIB_SOURCE_PATH% -LibOutputPath=lib -CMakeGenerator=VS2026 -MakeTarget=openxr_loader -CMakeAdditionalArguments="%CMAKE_COMMON_ARGUMENTS%" -SkipCreateChangelist || goto :error
call "%ENGINE_ROOT%\Build\BatchFiles\RunUAT.bat" BuildCMakeLib -TargetPlatform=Win64 -TargetArchitecture=ARM64 -TargetLib=openxr_loader -TargetLibVersion=%VERSION% -TargetConfigs=Release -TargetLibSourcePath=%TARGET_LIB_SOURCE_PATH% -LibOutputPath=lib -CMakeGenerator=VS2026 -MakeTarget=openxr_loader -CMakeAdditionalArguments="%CMAKE_COMMON_ARGUMENTS%" -SkipCreateChangelist || goto :error

echo.
echo %ESC%[92mWindows ARM64 openxr_loader build completed.%ESC%[0m
pause
exit /b 0

:error
set ERR=%errorlevel%
echo.
echo *** Windows ARM64 openxr_loader build FAILED with errorlevel %ERR% ***
pause
exit /b %ERR%
