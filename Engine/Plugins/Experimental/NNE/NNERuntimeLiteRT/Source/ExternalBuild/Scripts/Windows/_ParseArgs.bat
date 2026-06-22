@REM Copyright Epic Games, Inc. All Rights Reserved.
@ECHO OFF
SETLOCAL EnableExtensions EnableDelayedExpansion

REM ============================================================================
REM  _ParseArgs.bat -- shared argument parser for the LiteRT build/install scripts.
REM
REM  Usage:
REM    [-dir <WorkingDir>] [-platform "<list>"] [-build] [-install] [-stage-only]
REM    [-no-p4] [-require-p4] [-p4-cl <n>] [-p4-desc "<text>"] [-dry-run]
REM    [-no-reconcile-delete] [-offline] [-allow-dirty-source] [-help]
REM
REM  -platform values:
REM    (omitted)   Win64 only (default)
REM    Win64       Win64 only
REM    Android     Android only (+ host tools)
REM    Auto        Win64 + every discovered console extension (NO Android)
REM    All         Win64 + Android + every discovered console extension
REM    <P1> <P2>   only the named targets; each validated (unknown -> error)
REM
REM  A console <P> is "discovered" when
REM    Engine/Platforms/<P>/Plugins/Experimental/NNE/NNERuntimeLiteRT/Source/
REM      ExternalBuild/Scripts/Windows/BuildWindows.bat
REM  exists. Absent platforms silently no-op, so a non-NDA checkout still builds.
REM
REM  Exports: WORKING_DIR UE5_ROOT PLATFORM_LIST(console names) BUILD_WIN64
REM  BUILD_ANDROID DO_BUILD DO_INSTALL P4_ENABLED REQUIRE_P4 P4_CL P4_DESC
REM  RECONCILE_DELETE DRY_RUN OFFLINE ALLOW_DIRTY CLEAN ARGS_PARSED
REM ============================================================================

REM Defaults
REM Working/scratch dir defaults to the plugin's Intermediate/ (the UE convention
REM for non-versioned build scratch) -- NOT under Source/, so a console build's
REM multi-GB LiteRT clone + TensorFlow fetch + build trees never land in the
REM versioned tree. Override with -dir for an out-of-tree location.
FOR %%I IN ("%~dp0..\..\..\..\Intermediate\LiteRTExternalBuild") DO SET "WORKING_DIR=%%~fI"
FOR %%I IN ("%~dp0..\..\..\..\..\..\..\..\..") DO SET "UE5_ROOT=%%~fI"
SET "ENGINE_PLATFORMS_DIR=%UE5_ROOT%\Engine\Platforms"

SET "PLATFORM_LIST="
SET "BUILD_WIN64=1"
SET "BUILD_ANDROID="
SET "REQUEST_CONSOLES="
SET "DO_BUILD="
SET "DO_INSTALL="
SET "SAW_BUILD="
SET "SAW_INSTALL="
SET "P4_ENABLED=1"
SET "REQUIRE_P4="
SET "P4_CL="
SET "P4_DESC=LiteRT install"
SET "RECONCILE_DELETE=1"
SET "DRY_RUN="
SET "OFFLINE="
SET "ALLOW_DIRTY="
SET "CLEAN="

:parse
IF "%~1"=="" GOTO :after_parse

IF /I "%~1"=="-help"    GOTO :help
IF /I "%~1"=="--help"   GOTO :help
IF /I "%~1"=="/?"       GOTO :help

IF /I "%~1"=="-dir" (
	IF "%~2"=="" ( ECHO Error: -dir requires a path.>&2 & EXIT /B 2 )
	SET "WORKING_DIR=%~2"
	SHIFT & SHIFT & GOTO :parse
)

IF /I "%~1"=="-platform" (
	IF "%~2"=="" ( ECHO Error: -platform requires a value.>&2 & EXIT /B 2 )
	CALL :parse_platforms "%~2" || EXIT /B 1
	SHIFT & SHIFT & GOTO :parse
)

IF /I "%~1"=="-build"        ( SET "SAW_BUILD=1" & SHIFT & GOTO :parse )
IF /I "%~1"=="-install"      ( SET "SAW_INSTALL=1" & SHIFT & GOTO :parse )
IF /I "%~1"=="-stage-only"   ( SET "P4_ENABLED=" & SHIFT & GOTO :parse )
IF /I "%~1"=="-no-p4"        ( SET "P4_ENABLED=" & SHIFT & GOTO :parse )
IF /I "%~1"=="-require-p4"   ( SET "REQUIRE_P4=1" & SHIFT & GOTO :parse )
IF /I "%~1"=="-p4-cl" (
	IF "%~2"=="" ( ECHO Error: -p4-cl requires a changelist number.>&2 & EXIT /B 2 )
	SET "P4_CL=%~2" & SHIFT & SHIFT & GOTO :parse
)
IF /I "%~1"=="-p4-desc" (
	IF "%~2"=="" ( ECHO Error: -p4-desc requires a description.>&2 & EXIT /B 2 )
	SET "P4_DESC=%~2" & SHIFT & SHIFT & GOTO :parse
)
IF /I "%~1"=="-dry-run"             ( SET "DRY_RUN=1" & SHIFT & GOTO :parse )
IF /I "%~1"=="-no-reconcile-delete" ( SET "RECONCILE_DELETE=" & SHIFT & GOTO :parse )
IF /I "%~1"=="-offline"             ( SET "OFFLINE=1" & SHIFT & GOTO :parse )
IF /I "%~1"=="-allow-dirty-source"  ( SET "ALLOW_DIRTY=1" & SHIFT & GOTO :parse )
IF /I "%~1"=="-clean"               ( SET "CLEAN=1" & SHIFT & GOTO :parse )

ECHO Error: Unknown option: %~1>&2
ECHO Run with -help for usage.>&2
EXIT /B 2

:after_parse
REM Mode resolution: -build alone => build only; -install alone => install only;
REM neither (or both) => do both. Set each from its own flag first, then default
REM to both only when neither was named. (A nested-IF/ELSE here mis-binds the ELSE
REM to the inner IF, so do it as three flat statements.)
IF DEFINED SAW_BUILD   SET "DO_BUILD=1"
IF DEFINED SAW_INSTALL SET "DO_INSTALL=1"
IF NOT DEFINED SAW_BUILD IF NOT DEFINED SAW_INSTALL (
	SET "DO_BUILD=1"
	SET "DO_INSTALL=1"
)

:finish
REM Canonicalize WORKING_DIR.
FOR %%I IN ("%WORKING_DIR%") DO SET "WORKING_DIR=%%~fI"

ECHO ========================================================
ECHO  LiteRT build/install configuration
ECHO ========================================================
ECHO   Working dir : "%WORKING_DIR%"
ECHO   UE5 root    : "%UE5_ROOT%"
ECHO   Win64       : %BUILD_WIN64%      Android: %BUILD_ANDROID%
ECHO   Consoles    : %PLATFORM_LIST%
ECHO   Build       : %DO_BUILD%      Install: %DO_INSTALL%
ECHO   P4 enabled  : %P4_ENABLED%   Require P4: %REQUIRE_P4%   Dry run: %DRY_RUN%
ECHO   Offline     : %OFFLINE%   Clean: %CLEAN%
ECHO ========================================================
ECHO.

ENDLOCAL & (
	SET "WORKING_DIR=%WORKING_DIR%"
	SET "UE5_ROOT=%UE5_ROOT%"
	SET "PLATFORM_LIST=%PLATFORM_LIST%"
	SET "BUILD_WIN64=%BUILD_WIN64%"
	SET "BUILD_ANDROID=%BUILD_ANDROID%"
	SET "DO_BUILD=%DO_BUILD%"
	SET "DO_INSTALL=%DO_INSTALL%"
	SET "P4_ENABLED=%P4_ENABLED%"
	SET "REQUIRE_P4=%REQUIRE_P4%"
	SET "P4_CL=%P4_CL%"
	SET "P4_DESC=%P4_DESC%"
	SET "RECONCILE_DELETE=%RECONCILE_DELETE%"
	SET "DRY_RUN=%DRY_RUN%"
	SET "OFFLINE=%OFFLINE%"
	SET "ALLOW_DIRTY=%ALLOW_DIRTY%"
	SET "CLEAN=%CLEAN%"
	SET "ARGS_PARSED=1"
)
EXIT /B 0


:parse_platforms
REM Expand commas to spaces; dispatch each token. Sets BUILD_*/PLATFORM_LIST.
SET "arg=%~1"
SET "arg=%arg:"=%"
SET "arg=%arg:,= %"
REM A -platform value resets the default Win64-only assumption; rebuild explicitly.
SET "BUILD_WIN64="
SET "BUILD_ANDROID="
SET "PLATFORM_LIST="
FOR %%P IN (%arg%) DO (
	CALL :dispatch_token "%%~P" || (
		ECHO Error: Platform "%%~P" has no build support or does not exist.>&2
		EXIT /B 1
	)
)
REM If a value was given but resolved to nothing buildable, that's an error.
IF NOT DEFINED BUILD_WIN64 IF NOT DEFINED BUILD_ANDROID IF NOT DEFINED PLATFORM_LIST (
	ECHO Error: -platform produced no targets.>&2
	EXIT /B 1
)
EXIT /B 0

:dispatch_token
SET "T=%~1"
IF /I "%T%"=="Win64"   ( SET "BUILD_WIN64=1" & EXIT /B 0 )
IF /I "%T%"=="Android" ( SET "BUILD_ANDROID=1" & EXIT /B 0 )
IF /I "%T%"=="Auto"    ( SET "BUILD_WIN64=1" & CALL :discover_all & EXIT /B 0 )
IF /I "%T%"=="All"     ( SET "BUILD_WIN64=1" & SET "BUILD_ANDROID=1" & CALL :discover_all & EXIT /B 0 )
REM Otherwise treat as a console platform name; validate by build-script presence.
CALL :add_console "%T%"
EXIT /B %ERRORLEVEL%

:add_console
SET "P=%~1"
IF NOT DEFINED P EXIT /B 0
IF NOT EXIST "%ENGINE_PLATFORMS_DIR%\%P%\Plugins\Experimental\NNE\NNERuntimeLiteRT\Source\ExternalBuild\Scripts\Windows\BuildWindows.bat" (
	EXIT /B 1
)
REM Dedupe.
FOR %%X IN (%PLATFORM_LIST%) DO IF /I "%%X"=="%P%" EXIT /B 0
IF NOT DEFINED PLATFORM_LIST ( SET "PLATFORM_LIST=%P%" ) ELSE ( SET "PLATFORM_LIST=%PLATFORM_LIST% %P%" )
EXIT /B 0

:discover_all
IF NOT EXIST "%ENGINE_PLATFORMS_DIR%\" EXIT /B 0
FOR /D %%D IN ("%ENGINE_PLATFORMS_DIR%\*") DO (
	CALL :add_console "%%~nxD"
)
EXIT /B 0

:help
ECHO.
ECHO BuildAndInstallLiteRT.bat -- one-click build + install of NNERuntimeLiteRT.
ECHO.
ECHO   -dir ^<path^>          Scratch working/build dir (default ^<plugin^>\Intermediate\LiteRTExternalBuild)
ECHO   -platform ^<list^>     Win64 ^| Android ^| Auto ^| All ^| ^<console names...^>
ECHO                          (omitted = Win64 only)
ECHO                          Auto = Win64 + discovered consoles (no Android)
ECHO                          All  = Win64 + Android + discovered consoles
ECHO   -build / -install     Run only that phase (default: both)
ECHO   -stage-only, -no-p4   Stage artifacts into the tree; skip Perforce
ECHO   -require-p4           Fail (not warn) if no reachable P4 workspace
ECHO   -p4-cl ^<n^>           Reuse changelist n instead of creating one
ECHO   -p4-desc "^<text^>"    Changelist description
ECHO   -dry-run             Print every copy + would-open file; no writes, no P4
ECHO   -no-reconcile-delete  Omit -d from p4 reconcile (deletion opt-out)
ECHO   -offline             Never touch the network; fail on a cold download cache
ECHO   -allow-dirty-source  Permit a dirty cloned LiteRT tree (else fail/reset)
ECHO   -clean               Wipe each built platform's deliverable homes first, so
ECHO                          the build must regenerate them from scratch (+ -dry-run
ECHO                          previews the wipe). Pairs with the post-build verify.
ECHO   -help                This text
ECHO.
ENDLOCAL & SET "ARGS_PARSED=" & EXIT /B 10
