@REM Copyright Epic Games, Inc. All Rights Reserved.
@REM Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
@ECHO OFF
REM DisableDelayedExpansion is EXPLICIT: SETLOCAL inherits the caller's state
REM when the keyword is omitted, and BuildLiteRT/InstallLiteRT CALL this parser
REM from delayed-ON contexts -- inherited delayed expansion would corrupt '!'
REM in argument values at capture AND silently defeat the BANG_CHECK guards
REM below (the '!' is gone before they compare). NB a delayed-ON CALLER still
REM mangles '!' in literal arguments at its own CALL line before this script
REM runs; the supported entry (BuildAndInstallLiteRT.bat) is delayed-OFF.
SETLOCAL EnableExtensions DisableDelayedExpansion

REM ============================================================================
REM  _ParseArgs.bat -- shared argument parser for the LiteRT build/install scripts.
REM
REM  Usage:
REM    [-dir <WorkingDir>] [-platform "<list>"] [-build] [-install] [-stage-only]
REM    [-no-p4] [-require-p4] [-p4-cl <n>] [-p4-desc "<text>"] [-dry-run]
REM    [-no-reconcile-delete] [-allow-dirty-source] [-clean]
REM    [-aot-stage-dir <path>] [-help]
REM
REM  -platform values:
REM    (omitted)   Win64 only (default)
REM    Win64       Win64 only
REM    Android     Android only (+ host tools)
REM    AotHost     host-side LiteRT AOT set (LiteRtAot.dll + LiteRt.dll), built
REM                from LiteRT source alone -- no vendor SDK required
REM    AotHostQualcomm  Qualcomm cook set (LiteRtCompilerPlugin_Qualcomm.dll +
REM                the 3 QAIRT host DLLs); needs the QAIRT SDK (QAIRT_SDK_ROOT)
REM                -- never part of Auto/All, exactly as Android needs the NDK
REM    Auto        Win64 + every discovered console extension (NO Android/AotHost*)
REM    All         Win64 + Android + every discovered console extension (NO AotHost*)
REM    <P1> <P2>   only the named targets; each validated (unknown -> error)
REM
REM  A console <P> is "discovered" when
REM    Engine/Platforms/<P>/Plugins/Experimental/NNE/NNERuntimeLiteRT/Source/
REM      ExternalBuild/Scripts/Windows/BuildWindows.bat
REM  exists. Absent platforms silently no-op, so a non-NDA checkout still builds.
REM
REM  Exports: WORKING_DIR UE5_ROOT PLATFORM_LIST(console names) BUILD_WIN64
REM  BUILD_ANDROID BUILD_AOTHOST BUILD_AOTHOST_QUALCOMM AOT_STAGE_DIR DO_BUILD DO_INSTALL P4_ENABLED
REM  REQUIRE_P4 P4_CL P4_DESC RECONCILE_DELETE DRY_RUN ALLOW_DIRTY CLEAN
REM  ARGS_PARSED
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
SET "BUILD_AOTHOST="
SET "BUILD_AOTHOST_QUALCOMM="
SET "AOT_STAGE_DIR="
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
IF /I "%~1"=="-aot-stage-dir" (
	IF "%~2"=="" ( ECHO Error: -aot-stage-dir requires a path.>&2 & EXIT /B 2 )
	SET "AOT_STAGE_DIR=%~2"
	REM Flat dev stage is documented as "no P4" -- enforce it, don't just imply it.
	SET "P4_ENABLED="
	SHIFT & SHIFT & GOTO :parse
)
IF /I "%~1"=="-dry-run"             ( SET "DRY_RUN=1" & SHIFT & GOTO :parse )
IF /I "%~1"=="-no-reconcile-delete" ( SET "RECONCILE_DELETE=" & SHIFT & GOTO :parse )
IF /I "%~1"=="-allow-dirty-source"  ( SET "ALLOW_DIRTY=1" & SHIFT & GOTO :parse )
IF /I "%~1"=="-clean"               ( SET "CLEAN=1" & SHIFT & GOTO :parse )

ECHO Error: Unknown option: %~1>&2
ECHO Run with -help for usage.>&2
EXIT /B 2

:after_parse
REM -require-p4 demands a P4 install; -no-p4, -stage-only and -aot-stage-dir
REM all disable P4 for the run. Reject the contradiction instead of silently
REM ignoring the flag (the installer skips on P4_ENABLED before it ever
REM consults REQUIRE_P4).
IF NOT DEFINED P4_ENABLED IF DEFINED REQUIRE_P4 ( ECHO Error: -require-p4 conflicts with -no-p4/-stage-only/-aot-stage-dir ^(P4 is disabled for this run^).>&2 & EXIT /B 2 )
REM -aot-stage-dir scopes to the AotHost* halves but its implied -no-p4 is
REM process-wide: an in-tree platform in the same invocation would stage and
REM then silently skip ITS P4 reconcile. Reject the mix instead.
IF DEFINED AOT_STAGE_DIR (
	IF NOT DEFINED BUILD_AOTHOST IF NOT DEFINED BUILD_AOTHOST_QUALCOMM ( ECHO Error: -aot-stage-dir requires -platform AotHost and/or AotHostQualcomm.>&2 & EXIT /B 2 )
	IF DEFINED BUILD_WIN64 ( ECHO Error: -aot-stage-dir cannot combine with non-AotHost* platforms ^(Win64 requested^); use a separate invocation.>&2 & EXIT /B 2 )
	IF DEFINED BUILD_ANDROID ( ECHO Error: -aot-stage-dir cannot combine with non-AotHost* platforms ^(Android requested^); use a separate invocation.>&2 & EXIT /B 2 )
	IF DEFINED PLATFORM_LIST ( ECHO Error: -aot-stage-dir cannot combine with non-AotHost* platforms ^(consoles requested^); use a separate invocation.>&2 & EXIT /B 2 )
)
REM Canonicalize the two path exports BEFORE their '!' checks: %%~fI resolves a
REM relative path against the current directory, which can carry a '!' the raw
REM argument didn't -- validate the value that is exported, not the one received.
FOR %%I IN ("%WORKING_DIR%") DO SET "WORKING_DIR=%%~fI"
IF DEFINED AOT_STAGE_DIR FOR %%I IN ("%AOT_STAGE_DIR%") DO SET "AOT_STAGE_DIR=%%~fI"
REM These verbatim-captured exports feed scripts that DO run under
REM EnableDelayedExpansion, whose '!' pass corrupts values at their use sites.
REM The 'x' prefix keeps the substring expansion valid when the var is unset.
SET "BANG_CHECK=x%WORKING_DIR%"
IF NOT "%BANG_CHECK%"=="%BANG_CHECK:!=%" ( ECHO Error: the working dir must not contain '!' -- pass -dir with an absolute '!'-free path ^(the build scripts run under cmd delayed expansion; a relative -dir resolves against the current directory^).>&2 & EXIT /B 2 )
SET "BANG_CHECK=x%AOT_STAGE_DIR%"
IF NOT "%BANG_CHECK%"=="%BANG_CHECK:!=%" ( ECHO Error: -aot-stage-dir must not contain '!' once resolved to an absolute path ^(the build scripts run under cmd delayed expansion^).>&2 & EXIT /B 2 )
SET "BANG_CHECK=x%P4_DESC%"
IF NOT "%BANG_CHECK%"=="%BANG_CHECK:!=%" ( ECHO Error: -p4-desc must not contain '!' ^(the install script runs under cmd delayed expansion^).>&2 & EXIT /B 2 )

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
ECHO ========================================================
ECHO  LiteRT build/install configuration
ECHO ========================================================
ECHO   Working dir : "%WORKING_DIR%"
ECHO   UE5 root    : "%UE5_ROOT%"
ECHO   Win64       : %BUILD_WIN64%      Android: %BUILD_ANDROID%      AotHost: %BUILD_AOTHOST%      AotHostQualcomm: %BUILD_AOTHOST_QUALCOMM%
ECHO   Consoles    : %PLATFORM_LIST%
ECHO   Build       : %DO_BUILD%      Install: %DO_INSTALL%
ECHO   P4 enabled  : %P4_ENABLED%   Require P4: %REQUIRE_P4%   Dry run: %DRY_RUN%
ECHO   Clean       : %CLEAN%
ECHO ========================================================
ECHO.

ENDLOCAL & (
	SET "WORKING_DIR=%WORKING_DIR%"
	SET "UE5_ROOT=%UE5_ROOT%"
	SET "PLATFORM_LIST=%PLATFORM_LIST%"
	SET "BUILD_WIN64=%BUILD_WIN64%"
	SET "BUILD_ANDROID=%BUILD_ANDROID%"
	SET "BUILD_AOTHOST=%BUILD_AOTHOST%"
	SET "BUILD_AOTHOST_QUALCOMM=%BUILD_AOTHOST_QUALCOMM%"
	SET "AOT_STAGE_DIR=%AOT_STAGE_DIR%"
	SET "DO_BUILD=%DO_BUILD%"
	SET "DO_INSTALL=%DO_INSTALL%"
	SET "P4_ENABLED=%P4_ENABLED%"
	SET "REQUIRE_P4=%REQUIRE_P4%"
	SET "P4_CL=%P4_CL%"
	SET "P4_DESC=%P4_DESC%"
	SET "RECONCILE_DELETE=%RECONCILE_DELETE%"
	SET "DRY_RUN=%DRY_RUN%"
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
SET "BUILD_AOTHOST="
SET "BUILD_AOTHOST_QUALCOMM="
SET "PLATFORM_LIST="
FOR %%P IN (%arg%) DO (
	CALL :dispatch_token "%%~P" || (
		ECHO Error: Platform "%%~P" has no build support or does not exist.>&2
		EXIT /B 1
	)
)
REM If a value was given but resolved to nothing buildable, that's an error.
IF NOT DEFINED BUILD_WIN64 IF NOT DEFINED BUILD_ANDROID IF NOT DEFINED BUILD_AOTHOST IF NOT DEFINED BUILD_AOTHOST_QUALCOMM IF NOT DEFINED PLATFORM_LIST (
	ECHO Error: -platform produced no targets.>&2
	EXIT /B 1
)
EXIT /B 0

:dispatch_token
SET "T=%~1"
IF /I "%T%"=="Win64"   ( SET "BUILD_WIN64=1" & EXIT /B 0 )
IF /I "%T%"=="Android" ( SET "BUILD_ANDROID=1" & EXIT /B 0 )
IF /I "%T%"=="AotHost" ( SET "BUILD_AOTHOST=1" & EXIT /B 0 )
IF /I "%T%"=="AotHostQualcomm" ( SET "BUILD_AOTHOST_QUALCOMM=1" & EXIT /B 0 )
REM The AotHost* tokens are deliberately NOT part of Auto/All -- AotHostQualcomm
REM needs the QAIRT SDK on the host, exactly as Android needs the NDK; opt in by
REM naming them.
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
ECHO   -platform ^<list^>     Win64 ^| Android ^| AotHost ^| AotHostQualcomm ^| Auto ^| All ^| ^<console names...^>
ECHO                          (omitted = Win64 only)
ECHO                          AotHost = LiteRT AOT host set (LiteRtAot.dll + LiteRt.dll); no vendor SDK
ECHO                          AotHostQualcomm = Qualcomm cook set; needs QAIRT_SDK_ROOT
ECHO                          Auto = Win64 + discovered consoles (no Android/AotHost*)
ECHO                          All  = Win64 + Android + discovered consoles (no AotHost*)
ECHO   -aot-stage-dir ^<path^> AotHost* FLAT dev stage (cook DLLs in one dir; implies -no-p4;
ECHO                          only the AotHost* platforms may be requested alongside;
ECHO                          default = split in-tree staging into the plugin's
ECHO                          Binaries\ThirdParty homes, recorded for reconcile)
ECHO   -build / -install     Run only that phase (default: both)
ECHO   -stage-only, -no-p4   Stage artifacts into the tree; skip Perforce
ECHO   -require-p4           Fail (not warn) if no reachable P4 workspace
ECHO   -p4-cl ^<n^>           Reuse changelist n instead of creating one
ECHO   -p4-desc "^<text^>"    Changelist description
ECHO   -dry-run             Print every copy + would-open file; no writes, no P4
ECHO   -no-reconcile-delete  Omit -d from p4 reconcile (deletion opt-out)
ECHO   -allow-dirty-source  Permit a dirty cloned LiteRT tree (else fail/reset)
ECHO   -clean               Wipe each built platform's deliverable homes first, so
ECHO                          the build must regenerate them from scratch (+ -dry-run
ECHO                          previews the wipe). Pairs with the post-build verify.
ECHO   -help                This text
ECHO.
ENDLOCAL & SET "ARGS_PARSED=" & EXIT /B 10
