@REM Copyright Epic Games, Inc. All Rights Reserved.
@echo off

REM Android arm64 build of NNELiteRTCxx -- LiteRT's consumer-link sources, static-linked
REM into NNERuntimeLiteRT via PublicAdditionalLibraries (see ../../NNELiteRTCxx.Build.cs).
REM Mirrors the sibling Windows bat (see its header for the manifest-driven flow);
REM Android deltas: Makefile generator, and ANDROID_NDK_ROOT resolved below (no
REM vcvarsall -- BuildCMakeLib runs CMake directly with the NDK toolchain).
REM
REM Layout:
REM   <MODULE>/litert/                      source tree (.cc + .h), shared with Win64
REM   <MODULE>/<version>/CMakeLists.txt      references ../litert/ for sources
REM   <MODULE>/<version>/lib/Android/ARM64/Release/libNNELiteRTCxx.a   build output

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
    echo     Run NNELiteRTAbseil/BuildForUE/Android/BuildForAndroid.bat first. 1>&2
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

REM Locate the Android NDK -- BuildCMakeLib runs CMake directly, so ANDROID_NDK_ROOT
REM must be in the environment. Honor an existing value; else use the newest NDK.
if "%ANDROID_NDK_ROOT%"=="" (
    set "ANDROID_SDK_NDK_DIR=%LOCALAPPDATA%\Android\Sdk\ndk"
    if not exist "!ANDROID_SDK_NDK_DIR!" (
        echo ANDROID_NDK_ROOT not set and no NDK found at !ANDROID_SDK_NDK_DIR!.
        exit /b 1
    )
    REM Newest NDK: last version dir by name (27.2.x sorts after 26.x).
    for /f "delims=" %%V in ('dir /b /ad /o-n "!ANDROID_SDK_NDK_DIR!"') do (
        set "ANDROID_NDK_ROOT=!ANDROID_SDK_NDK_DIR!\%%V"
        goto :ndk_found
    )
    echo No NDK version dir found under !ANDROID_SDK_NDK_DIR!.
    exit /b 1
)
:ndk_found
echo Using ANDROID_NDK_ROOT=!ANDROID_NDK_ROOT!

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

REM Step 2 -- drive CMake via BuildCMakeLib (Android, ARM64, Release). The Android
REM Makefile platform class registers as Makefile_Android in BuildCMakeLib.Automation.cs.
set CMAKE_ADDITIONAL_ARGUMENTS=-DCMAKE_CXX_STANDARD=20 -DCMAKE_POSITION_INDEPENDENT_CODE=TRUE -DBUILD_SHARED_LIBS=OFF -DABSL_INCLUDE_DIR="%ABSL_INCLUDE_DIR%" -DNNELITERT_INCLUDE_DIR="%NNELITERT_INCLUDE_DIR%"
call "%ENGINE_ROOT%\Build\BatchFiles\RunUAT.bat" BuildCMakeLib -TargetPlatform=Android -TargetArchitecture=ARM64 -TargetLib=NNELiteRTCxx -TargetLibVersion=%LITERT_VERSION% -TargetRootDir=%LIB_ROOT%%LITERT_VERSION% -TargetLibSourcePath=%LIB_ROOT%%LITERT_VERSION% -TargetConfigs=Release -LibOutputPath=lib -BinOutputPath=bin -CMakeGenerator=Makefile -CMakeAdditionalArguments="%CMAKE_ADDITIONAL_ARGUMENTS%" -SkipCreateChangelist -SkipCleanup
set RUNUAT_EXIT=!errorlevel!

REM Always release the subst, even on build failure.
subst %SUBST_DRIVE% /D

if %RUNUAT_EXIT% neq 0 (
    echo BuildCMakeLib failed with exit code %RUNUAT_EXIT%.
    endlocal & exit /b %RUNUAT_EXIT%
)

echo.
echo Build complete. Output:
echo   %VERSION_DIR%\lib\Android\ARM64\Release\libNNELiteRTCxx.a
endlocal & exit /b 0
