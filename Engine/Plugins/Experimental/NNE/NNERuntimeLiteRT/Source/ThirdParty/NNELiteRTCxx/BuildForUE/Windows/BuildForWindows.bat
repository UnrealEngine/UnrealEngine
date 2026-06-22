@REM Copyright Epic Games, Inc. All Rights Reserved.
@echo off

REM Build the NNELiteRTCxx static lib -- LiteRT's consumer-link sources, static-linked
REM into NNERuntimeLiteRT via PublicAdditionalLibraries (see ../../NNELiteRTCxx.Build.cs).
REM
REM Versions come from Source/ExternalBuild/VersionManifest.txt: version dir =
REM LiteRT.GitTag minus the leading 'v', sibling abseil include = Abseil.Version.
REM The manual edits on a version bump are <version>/CMakeLists.txt (source list) and
REM NNELiteRTCxx.Build.cs (lib paths); this script fails fast until they exist.
REM
REM Layout:
REM   <MODULE>/litert/                      source tree (.cc + .h)
REM   <MODULE>/<version>/CMakeLists.txt      references ../litert/ for sources
REM   <MODULE>/<version>/lib/Win64/Release/NNELiteRTCxx.lib   build output
REM
REM Pipeline:
REM   1. Resolve + sanity-check manifest versions and sibling include paths
REM   2. subst a drive to <MODULE> so the CMakeLists's ../litert/ refs resolve
REM      (also short-paths the tree under MSVC's 260-char limit)
REM   3. RunUAT BuildCMakeLib (Win64, NinjaBuild) against <version>/CMakeLists.txt
REM   4. Release the subst (even on failure)

setlocal enabledelayedexpansion

set "MODULE_ROOT=%~dp0..\.."
set "THIRDPARTY_ROOT=%~dp0..\..\.."
set "ENGINE_ROOT=%~dp0..\..\..\..\..\..\..\..\.."
set "EXTSCRIPTS=%~dp0..\..\..\..\ExternalBuild\Scripts\Windows"

call "%EXTSCRIPTS%\_ReadManifest.bat" || exit /b 1
REM LITERT_VERSION tracks the LiteRT release (GitTag minus 'v'). Not "VERSION":
REM it leaks to RunUAT/MSBuild as $(Version) and overrides UAT's own assembly version.
set "LITERT_VERSION=%M_LiteRT_GitTag%"
if /i "%LITERT_VERSION:~0,1%"=="v" set "LITERT_VERSION=%LITERT_VERSION:~1%"
set "VERSION_DIR=%MODULE_ROOT%\%LITERT_VERSION%"
set "ABSL_INCLUDE_DIR=%THIRDPARTY_ROOT%\NNELiteRTAbseil\%M_Abseil_Version%\include"
set "NNELITERT_INCLUDE_DIR=%THIRDPARTY_ROOT%\NNELiteRT\Internal"

REM vcvarsall: use the path _Preflight.bat exported, or discover it locally.
if not defined VCVARSALL_PATH (
    for %%E in (Enterprise Professional Community BuildTools) do (
        if not defined VCVARSALL_PATH if exist "C:\Program Files\Microsoft Visual Studio\2022\%%E\VC\Auxiliary\Build\vcvarsall.bat" (
            set "VCVARSALL_PATH=C:\Program Files\Microsoft Visual Studio\2022\%%E\VC\Auxiliary\Build\vcvarsall.bat"
        )
    )
)
if not defined VCVARSALL_PATH (
    echo [X] vcvarsall.bat not found under "C:\Program Files\Microsoft Visual Studio\2022"; set VCVARSALL_PATH. 1>&2
    exit /b 1
)

REM Sanity-check the version dir + sibling includes before invoking CMake.
if not exist "%VERSION_DIR%\CMakeLists.txt" (
    echo [X] "%VERSION_DIR%\CMakeLists.txt" not found. New LiteRT version? 1>&2
    echo     Create ^<module^>/%LITERT_VERSION%/CMakeLists.txt from the previous version dir 1>&2
    echo     and review NNELITERTCXX_SOURCES against litert_cc_sdk_srcs.txt in the 1>&2
    echo     SDK zip ^(manifest LiteRT.CcSdk.Url^). 1>&2
    exit /b 1
)
if not exist "%ABSL_INCLUDE_DIR%\absl" (
    echo [X] Cannot find absl headers at "%ABSL_INCLUDE_DIR%". 1>&2
    echo     Run NNELiteRTAbseil/BuildForUE/Windows/BuildForWindows.bat first. 1>&2
    exit /b 1
)
if not exist "%NNELITERT_INCLUDE_DIR%\litert" (
    echo [X] Cannot find LiteRT C headers at "%NNELITERT_INCLUDE_DIR%". 1>&2
    exit /b 1
)
if not exist "%MODULE_ROOT%\litert" (
    echo [X] Cannot find litert source tree at "%MODULE_ROOT%\litert". 1>&2
    exit /b 1
)

REM Clear read-only on synced P4 libs so the build can overwrite in place.
attrib -R "%VERSION_DIR%\lib\*" /S >nul 2>&1

REM Step 1 -- subst MAX_PATH workaround (drive -> MODULE_ROOT so ../litert resolves)
for %%D in (Z Y X) do (
    if not exist %%D:\ (
        set SUBST_DRIVE=%%D:
        goto :found_drive
    )
)
echo No free drive letter for subst (tried Z, Y, X).
exit /b 1
:found_drive
subst %SUBST_DRIVE% "%MODULE_ROOT%" || (
    echo Failed to subst %SUBST_DRIVE% to "%MODULE_ROOT%".
    exit /b 1
)
set LIB_ROOT=%SUBST_DRIVE%\
echo Substituted %SUBST_DRIVE% to short-path the build tree.

REM Step 2 -- drive CMake via BuildCMakeLib. -TargetRootDir/-TargetLibSourcePath point
REM at <subst>:\<version> (overrides BuildCMakeLib's engine-tree default); the sibling
REM -DABSL_INCLUDE_DIR/-DNNELITERT_INCLUDE_DIR are absolute so they survive the subst
REM (they live outside MODULE_ROOT).
set CMAKE_ADDITIONAL_ARGUMENTS=-DCMAKE_CXX_STANDARD=20 -DCMAKE_POSITION_INDEPENDENT_CODE=TRUE -DBUILD_SHARED_LIBS=OFF -DABSL_INCLUDE_DIR="%ABSL_INCLUDE_DIR%" -DNNELITERT_INCLUDE_DIR="%NNELITERT_INCLUDE_DIR%"
call "%VCVARSALL_PATH%" x64
call "%ENGINE_ROOT%\Build\BatchFiles\RunUAT.bat" BuildCMakeLib -TargetPlatform=Win64 -TargetArchitecture=x64 -TargetLib=NNELiteRTCxx -TargetLibVersion=%LITERT_VERSION% -TargetRootDir=%LIB_ROOT%%LITERT_VERSION% -TargetLibSourcePath=%LIB_ROOT%%LITERT_VERSION% -TargetConfigs=Release -LibOutputPath=lib -BinOutputPath=bin -CMakeGenerator=NinjaBuild -CMakeAdditionalArguments="%CMAKE_ADDITIONAL_ARGUMENTS%" -SkipCreateChangelist -SkipCleanup
set RUNUAT_EXIT=!errorlevel!

REM Always release the subst, even on build failure.
subst %SUBST_DRIVE% /D

if %RUNUAT_EXIT% neq 0 (
    echo BuildCMakeLib failed with exit code %RUNUAT_EXIT%.
    endlocal & exit /b %RUNUAT_EXIT%
)

echo.
echo Build complete. Output:
echo   %VERSION_DIR%\lib\Win64\Release\NNELiteRTCxx.lib
endlocal & exit /b 0
