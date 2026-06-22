@REM Copyright Epic Games, Inc. All Rights Reserved.
@echo off

REM Android arm64 build of the NNERuntimeLiteRT-vendored abseil-cpp.
REM Versions/URLs/tags come from Source/ExternalBuild/VersionManifest.txt; see the
REM module README for per-step rationale and the SDK-bump procedure.
REM
REM Pipeline:
REM   0. Fetch + hash-verify the source archive
REM   1. Extract into <version>/src/
REM   2. Patch ABSL_OPTION_INLINE_NAMESPACE_NAME -> Abseil.InlineNamespace, then verify
REM   3. Build via BuildCMakeLib (Android, ARM64, Release)
REM   4. Refresh <version>/include/ from the patched src/
REM   5. Delete src/
REM
REM Output: <version>/lib/Android/ARM64/Release/libabsl_*.a (~90 .a files)

setlocal enabledelayedexpansion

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

set "MODULE_ROOT=%~dp0..\.."
set "ENGINE_ROOT=%~dp0..\..\..\..\..\..\..\..\.."
set "EXTSCRIPTS=%~dp0..\..\..\..\ExternalBuild\Scripts\Windows"

call "%EXTSCRIPTS%\_ReadManifest.bat" || exit /b 1
REM ABSL_VERSION, not VERSION -- VERSION leaks to RunUAT/MSBuild as $(Version).
set "ABSL_VERSION=%M_Abseil_Version%"
set "ZIP_NAME=%M_Abseil_Archive%"
set "ZIP_PATH=%MODULE_ROOT%\%ZIP_NAME%"
set "VERSION_DIR=%MODULE_ROOT%\%ABSL_VERSION%"
for /f "delims=." %%A in ("%ABSL_VERSION%") do set "UPSTREAM_TAG=lts_%%A"
set "EXTRACT_DIR_NAME=%ZIP_NAME:~0,-4%"

REM Step 0 -- fetch (if missing) + hash-verify the source archive.
call "%EXTSCRIPTS%\_Download.bat" "%M_Abseil_Url%" "%ZIP_PATH%" "%M_Abseil_Sha256%" || exit /b 1

if not exist "%VERSION_DIR%" mkdir "%VERSION_DIR%"
REM Clear read-only on synced P4 files so the build can overwrite in place.
attrib -R "%VERSION_DIR%\*" /S >nul 2>&1

REM Step 1 -- extract into <version>/src/, clearing stale dirs from an interrupted run.
if exist "%VERSION_DIR%\src" rmdir /s /q "%VERSION_DIR%\src"
if exist "%VERSION_DIR%\%EXTRACT_DIR_NAME%" rmdir /s /q "%VERSION_DIR%\%EXTRACT_DIR_NAME%"
if exist "%VERSION_DIR%\src" ( echo Could not remove stale "%VERSION_DIR%\src" ^(locked file?^); remove it manually. & exit /b 1 )
if exist "%VERSION_DIR%\%EXTRACT_DIR_NAME%" ( echo Could not remove stale "%VERSION_DIR%\%EXTRACT_DIR_NAME%"; remove it manually. & exit /b 1 )
echo Extracting "%ZIP_NAME%" to src/ ...
powershell -NoProfile -Command "Expand-Archive -Path '%ZIP_PATH%' -DestinationPath '%VERSION_DIR%' -Force; Rename-Item -Path '%VERSION_DIR%\%EXTRACT_DIR_NAME%' -NewName 'src'" || exit /b 1

REM Step 2 -- patch options.h, then verify the define actually changed.
echo Patching ABSL_OPTION_INLINE_NAMESPACE_NAME %UPSTREAM_TAG% -^> %M_Abseil_InlineNamespace% ...
powershell -NoProfile -Command "$f='%VERSION_DIR%\src\absl\base\options.h'; (Get-Content $f -Raw) -replace '%UPSTREAM_TAG%', '%M_Abseil_InlineNamespace%' | Set-Content -NoNewline $f" || exit /b 1
findstr /C:"#define ABSL_OPTION_INLINE_NAMESPACE_NAME %M_Abseil_InlineNamespace%" "%VERSION_DIR%\src\absl\base\options.h" >NUL || (
    echo [X] namespace patch did not take: options.h does not define the tag 1>&2
    echo     %M_Abseil_InlineNamespace%. Upstream default no longer matches the 1>&2
    echo     derived "%UPSTREAM_TAG%" -- check absl/base/options.h in the archive. 1>&2
    exit /b 1
)

REM Step 3 -- build via BuildCMakeLib with subst MAX_PATH workaround.
for %%D in (Z Y X) do (
    if not exist %%D:\ (
        set SUBST_DRIVE=%%D:
        goto :found_drive
    )
)
echo No free drive letter for subst (tried Z, Y, X).
exit /b 1
:found_drive
subst %SUBST_DRIVE% "%VERSION_DIR%" || (
    echo Failed to subst %SUBST_DRIVE% to "%VERSION_DIR%".
    exit /b 1
)
set LIB_ROOT=%SUBST_DRIVE%\
echo Substituted %SUBST_DRIVE% to short-path the build tree.

set CMAKE_ADDITIONAL_ARGUMENTS=-DCMAKE_CXX_STANDARD=20 -DCMAKE_POSITION_INDEPENDENT_CODE=TRUE -DBUILD_SHARED_LIBS=OFF -DABSL_PROPAGATE_CXX_STD=ON -DABSL_ENABLE_INSTALL=ON
call "%ENGINE_ROOT%\Build\BatchFiles\RunUAT.bat" BuildCMakeLib -TargetPlatform=Android -TargetArchitecture=ARM64 -TargetLib=NNELiteRTAbseil -TargetLibVersion=%ABSL_VERSION% -TargetRootDir=%LIB_ROOT% -TargetLibSourcePath=%LIB_ROOT%src -TargetConfigs=Release -LibOutputPath=lib -BinOutputPath=bin -IncludeOutputPath=include -CMakeGenerator=Makefile -CMakeAdditionalArguments="%CMAKE_ADDITIONAL_ARGUMENTS%" -SkipCreateChangelist -SkipCleanup
set RUNUAT_EXIT=!errorlevel!

REM Always release the subst, even on build failure.
subst %SUBST_DRIVE% /D

if %RUNUAT_EXIT% neq 0 (
    echo BuildCMakeLib failed with exit code %RUNUAT_EXIT%; leaving src/ in place for diagnosis.
    endlocal & exit /b %RUNUAT_EXIT%
)

REM Step 4 -- rebuild include/absl/ from the patched src/ (unconditional; avoids stale-tag headers).
echo Refreshing include/absl/ from src/absl/ (.h, .inc only) ...
if exist "%VERSION_DIR%\include" rmdir /s /q "%VERSION_DIR%\include"
robocopy "%VERSION_DIR%\src\absl" "%VERSION_DIR%\include\absl" *.h *.inc /S /NFL /NDL /NJH /NJS /NC /NS >nul
if errorlevel 8 (
    echo robocopy failed copying headers to include/.
    endlocal & exit /b 1
)

REM Step 5 -- delete src/.
echo Removing src/ ...
rmdir /s /q "%VERSION_DIR%\src"

echo.
echo Build complete. Output:
echo   %VERSION_DIR%\lib\Android\ARM64\Release\libabsl_*.a
endlocal & exit /b 0
