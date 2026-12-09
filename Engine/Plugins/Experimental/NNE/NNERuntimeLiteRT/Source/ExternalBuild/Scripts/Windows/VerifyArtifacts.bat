@REM Copyright Epic Games, Inc. All Rights Reserved.
@REM Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
@ECHO OFF
REM DisableDelayedExpansion is explicit: SETLOCAL otherwise inherits the
REM caller's state (BuildLiteRT runs delayed-ON), and this script must keep
REM '!' in paths verbatim. NB a delayed-ON caller mangles '!' at its OWN call
REM site before this script runs -- for the pipeline, _ParseArgs rejects '!'
REM in -aot-stage-dir for exactly that reason.
SETLOCAL EnableExtensions DisableDelayedExpansion
REM ============================================================================
REM  VerifyArtifacts.bat [Win64|Android|AndroidQualcomm|AotHost|AotHostQualcomm] [-stage-dir <dir>]
REM  [-v] -- assert the build produced its deliverables for one platform (default
REM  Win64). Arguments may appear in any order; unknown arguments are rejected
REM  (so "-v Android" can't silently verify Win64).
REM
REM  Win64/Android: derives the volatile absl_* set from NNELiteRTAbseil.Build.cs
REM  Libs[] and checks the fixed LiteRT/Cxx deliverables (runtime SHA + inline-
REM  namespace pins from the manifest) at their FINAL homes via verify_artifacts.py.
REM  AndroidQualcomm: the Qualcomm Android payload -- every library the UPL copies
REM  exists and every .so in the folder is copied, plus the generated staged
REM  SoC table header vs the staged Skel+Stub pairs -- via GenerateQualcommSocTable.bat
REM  -verify. Generic Android passes with the Qualcomm payload absent.
REM  AotHost / AotHostQualcomm: bespoke shape (no consumer Libs[] to derive from)
REM  -- each half of the cook-box set via verify_aot_host.py: presence + x64 +
REM  import closure for every DLL; golden-build SHA pins (in-tree home only --
REM  a dev stage is hash-printed), the C-ABI export set, the embedded LiteRT
REM  version and the staged-header byte-identity vs its AotCApi source (in-tree
REM  only) for the LiteRT half; QAIRT SHA pins for the Qualcomm half.
REM  -stage-dir <dir> (AotHost* only) verifies the flat dev stage instead of the
REM  in-tree homes. The layout comes from the command line ONLY -- never from the
REM  environment -- so a leftover AOT_STAGE_DIR can't redirect verification.
REM  The BUILD-output check -- distinct from VendorCcSdk.bat -verify (source
REM  inputs) and the install staging. Wired into BuildLiteRT after each phase.
REM ============================================================================

REM Capture the script dir up front: SHIFT in the parse loop rewrites %0, so a
REM later %~dp0 would resolve against the cwd instead of this script.
SET "SCRIPT_DIR=%~dp0"
SET "PLAT=Win64"
SET "PLAT_COUNT=0"
SET "VERBOSE="
SET "STAGE_DIR="

:ParseArgs
IF "%~1"=="" GOTO ArgsDone
IF /I "%~1"=="Win64"     ( SET "PLAT=Win64"        & SET /A PLAT_COUNT+=1 & SHIFT & GOTO ParseArgs )
IF /I "%~1"=="Android"   ( SET "PLAT=Android"      & SET /A PLAT_COUNT+=1 & SHIFT & GOTO ParseArgs )
IF /I "%~1"=="AndroidQualcomm" ( SET "PLAT=AndroidQualcomm" & SET /A PLAT_COUNT+=1 & SHIFT & GOTO ParseArgs )
IF /I "%~1"=="AotHost"   ( SET "PLAT=AotHost"      & SET /A PLAT_COUNT+=1 & SHIFT & GOTO ParseArgs )
IF /I "%~1"=="AotHostQualcomm" ( SET "PLAT=AotHostQualcomm" & SET /A PLAT_COUNT+=1 & SHIFT & GOTO ParseArgs )
IF /I "%~1"=="-v"        ( SET "VERBOSE=--verbose" & SHIFT & GOTO ParseArgs )
IF /I "%~1"=="-verbose"  ( SET "VERBOSE=--verbose" & SHIFT & GOTO ParseArgs )
IF /I "%~1"=="--verbose" ( SET "VERBOSE=--verbose" & SHIFT & GOTO ParseArgs )
IF /I "%~1"=="-stage-dir" (
	IF "%~2"=="" ( ECHO [X] VerifyArtifacts: -stage-dir requires a path. 1>&2 & ENDLOCAL & EXIT /B 1 )
	REM Same policy as duplicate platform tokens: a repeat would silently
	REM last-win and leave the first-named stage dir unverified.
	IF DEFINED STAGE_DIR ( ECHO [X] VerifyArtifacts: -stage-dir given more than once. 1>&2 & ENDLOCAL & EXIT /B 1 )
	SET "STAGE_DIR=%~2"
	SHIFT & SHIFT & GOTO ParseArgs
)
ECHO [X] VerifyArtifacts: unknown argument "%~1". 1>&2
ENDLOCAL & EXIT /B 1
:ArgsDone
REM One platform per invocation: a second token would silently last-win and
REM leave the first platform's deliverables unverified.
IF %PLAT_COUNT% GTR 1 (
	ECHO [X] VerifyArtifacts: more than one platform token given; this script verifies exactly one per invocation. 1>&2
	ENDLOCAL & EXIT /B 1
)
IF DEFINED STAGE_DIR IF /I NOT "%PLAT%"=="AotHost" IF /I NOT "%PLAT%"=="AotHostQualcomm" (
	ECHO [X] VerifyArtifacts: -stage-dir applies only to AotHost / AotHostQualcomm. 1>&2
	ENDLOCAL & EXIT /B 1
)
REM A trailing '\' inside the quoted --stage-dir token is an escaped quote to
REM the python argv parser and swallows every following flag. Appending '.'
REM names the same directory and stays argv-safe (drive roots included; the
REM 'x' sentinel keeps the substring expansion valid when STAGE_DIR is unset).
SET "STAGE_DIR_TAIL=x%STAGE_DIR%"
IF "%STAGE_DIR_TAIL:~-1%"=="\" SET "STAGE_DIR=%STAGE_DIR%."

CALL "%SCRIPT_DIR%_ReadManifest.bat" || EXIT /B 1

FOR %%I IN ("%SCRIPT_DIR%..\..\..\..")             DO SET "PLUGIN_ROOT=%%~fI"
FOR %%I IN ("%SCRIPT_DIR%..\..\..\..\..\..\..\..") DO SET "ENGINE_ROOT=%%~fI"
SET "PY=%SCRIPT_DIR%verify_artifacts.py"

CALL "%ENGINE_ROOT%\Source\ThirdParty\Python3\PythonVersions.bat" Win64 >NUL 2>&1
SET "PYTHON=%PYTHON_EXE%"
IF NOT EXIST "%PYTHON%" SET "PYTHON=python"

SET "LITERT_VERSION=%M_LiteRT_GitTag%"
IF /I "%LITERT_VERSION:~0,1%"=="v" SET "LITERT_VERSION=%LITERT_VERSION:~1%"

REM The AotHost halves and the Qualcomm Android payload have their own verifiers below.
IF /I "%PLAT%"=="AotHost" GOTO :VerifyAotHost
IF /I "%PLAT%"=="AndroidQualcomm" GOTO :VerifyAndroidQualcomm
IF /I "%PLAT%"=="AotHostQualcomm" GOTO :VerifyAotHostQualcomm

REM Per-platform runtime SHA pin (DLL on Win64, .so on Android).
IF /I "%PLAT%"=="Win64" ( SET "RUNTIME_SHA=%M_LiteRT_Win64Dll_Sha256%" ) ELSE ( SET "RUNTIME_SHA=%M_LiteRT_AndroidSo_Sha256%" )

ECHO.
ECHO #### Verify build artifacts ^(%PLAT%^)
ECHO "%PYTHON%" "%PY%" --plugin-root "%PLUGIN_ROOT%" --platform "%PLAT%" --absl-version "%M_Abseil_Version%" --litert-version "%LITERT_VERSION%" --absl-namespace "%M_Abseil_InlineNamespace%" --runtime-sha "%RUNTIME_SHA%" %VERBOSE%
"%PYTHON%" "%PY%" --plugin-root "%PLUGIN_ROOT%" --platform "%PLAT%" --absl-version "%M_Abseil_Version%" --litert-version "%LITERT_VERSION%" --absl-namespace "%M_Abseil_InlineNamespace%" --runtime-sha "%RUNTIME_SHA%" %VERBOSE%
SET "RC=%ERRORLEVEL%"

IF NOT "%RC%"=="0" ( ECHO #### FAILED ^(exit %RC%^) 1>&2 & ENDLOCAL & EXIT /B %RC% )
ECHO #### DONE
ENDLOCAL & EXIT /B 0


:VerifyAotHost
REM LiteRT half (LiteRtAot.dll + LiteRt.dll) -- no vendor SDK; C-ABI export set
REM + embedded LiteRT version in both layouts. Golden-build manifest pins apply
REM only at the in-tree home: a -stage-dir dev stage is a fresh local build,
REM never byte-comparable to the golden pins, so its DLLs are hash-printed.
REM The in-tree layout also checks the staged consumer header byte-matches its
REM AotCApi wrapper source (the flat dev stage never stages the header).
REM Default = the in-tree home; -stage-dir (passed through by a -aot-stage-dir
REM build) switches to the flat layout.
REM LAYOUT_ARGS deliberately uses unquoted SET: the value must embed quotes
REM around the dir, and SET "..." would toggle those off -- putting the path
REM text in an UNQUOTED window where ^& ^( ^) in it become live metacharacters.
IF DEFINED STAGE_DIR (
	SET LAYOUT_ARGS=--stage-dir "%STAGE_DIR%" --only litert
) ELSE (
	SET LAYOUT_ARGS=--aot-dir "%PLUGIN_ROOT%\Binaries\ThirdParty\NNELiteRTAotHost\Win64" --litert-aot-sha "%M_AotHost_LiteRtAotDll_Sha256%" --litert-sha "%M_AotHost_LiteRtDll_Sha256%" --header "%PLUGIN_ROOT%\Source\ThirdParty\NNELiteRTAotHost\Internal\LiteRtAot.h" --header-source "%PLUGIN_ROOT%\Source\ExternalBuild\AotCApi\LiteRtAot.h"
)
ECHO.
ECHO #### Verify build artifacts ^(AotHost^)
"%PYTHON%" "%SCRIPT_DIR%verify_aot_host.py" %LAYOUT_ARGS% --litert-version "%LITERT_VERSION%" %VERBOSE%
SET "RC=%ERRORLEVEL%"
IF NOT "%RC%"=="0" ( ECHO #### FAILED ^(exit %RC%^) 1>&2 & ENDLOCAL & EXIT /B %RC% )
ECHO #### DONE
ENDLOCAL & EXIT /B 0

:VerifyAotHostQualcomm
REM Qualcomm half (vendor plugin + 3 QAIRT DLLs); the QAIRT SHA pins come from
REM the manifest. Same flat-layout switch as :VerifyAotHost.
IF DEFINED STAGE_DIR (
	SET LAYOUT_ARGS=--stage-dir "%STAGE_DIR%" --only qualcomm
) ELSE (
	SET LAYOUT_ARGS=--vendor-dir "%PLUGIN_ROOT%\Binaries\ThirdParty\NNELiteRTNpuQualcomm\Win64"
)
ECHO.
ECHO #### Verify build artifacts ^(AotHostQualcomm^)
"%PYTHON%" "%SCRIPT_DIR%verify_aot_host.py" %LAYOUT_ARGS% --qnn-htp-sha "%M_Qairt_QnnHtpDll_Sha256%" --htp-prepare-sha "%M_Qairt_HtpPrepareDll_Sha256%" --qnn-system-sha "%M_Qairt_QnnSystemDll_Sha256%" %VERBOSE%
SET "RC=%ERRORLEVEL%"
IF NOT "%RC%"=="0" ( ECHO #### FAILED ^(exit %RC%^) 1>&2 & ENDLOCAL & EXIT /B %RC% )
ECHO #### DONE
ENDLOCAL & EXIT /B 0

:VerifyAndroidQualcomm
REM Qualcomm Android payload: the UPL copy set vs the binaries folder (both
REM directions) and the generated staged SoC table header vs the staged pairs.
REM GenerateQualcommSocTable.bat prints its own banner and DONE.
CALL "%SCRIPT_DIR%GenerateQualcommSocTable.bat" -verify
SET "RC=%ERRORLEVEL%"
IF NOT "%RC%"=="0" ( ECHO #### FAILED ^(Qualcomm Android payload, exit %RC%^) 1>&2 & ENDLOCAL & EXIT /B %RC% )
ENDLOCAL & EXIT /B 0
