@REM Copyright Epic Games, Inc. All Rights Reserved.
@ECHO OFF
SETLOCAL EnableExtensions
REM ============================================================================
REM  VerifyArtifacts.bat [Win64|Android] [-v] -- assert the build produced its
REM  deliverables for one platform (default Win64). Platform and -v may appear in
REM  any order; unknown arguments are rejected (so "-v Android" can't silently
REM  verify Win64).
REM
REM  Derives the volatile absl_* set from NNELiteRTAbseil.Build.cs Libs[] and
REM  checks the fixed LiteRT/Cxx deliverables (runtime SHA + inline-namespace
REM  pins from the manifest) at their FINAL homes via verify_artifacts.py. The
REM  BUILD-output check -- distinct from VendorCcSdk.bat -verify (source inputs)
REM  and the install staging. Wired into BuildLiteRT after each phase.
REM ============================================================================

REM Capture the script dir up front: SHIFT in the parse loop rewrites %0, so a
REM later %~dp0 would resolve against the cwd instead of this script.
SET "SCRIPT_DIR=%~dp0"
SET "PLAT=Win64"
SET "VERBOSE="

:ParseArgs
IF "%~1"=="" GOTO ArgsDone
IF /I "%~1"=="Win64"     ( SET "PLAT=Win64"        & SHIFT & GOTO ParseArgs )
IF /I "%~1"=="Android"   ( SET "PLAT=Android"      & SHIFT & GOTO ParseArgs )
IF /I "%~1"=="-v"        ( SET "VERBOSE=--verbose" & SHIFT & GOTO ParseArgs )
IF /I "%~1"=="-verbose"  ( SET "VERBOSE=--verbose" & SHIFT & GOTO ParseArgs )
IF /I "%~1"=="--verbose" ( SET "VERBOSE=--verbose" & SHIFT & GOTO ParseArgs )
ECHO [X] VerifyArtifacts: unknown argument "%~1". 1>&2
ENDLOCAL & EXIT /B 1
:ArgsDone

CALL "%SCRIPT_DIR%_ReadManifest.bat" || EXIT /B 1

FOR %%I IN ("%SCRIPT_DIR%..\..\..\..")             DO SET "PLUGIN_ROOT=%%~fI"
FOR %%I IN ("%SCRIPT_DIR%..\..\..\..\..\..\..\..") DO SET "ENGINE_ROOT=%%~fI"
SET "PY=%SCRIPT_DIR%verify_artifacts.py"

SET "LITERT_VERSION=%M_LiteRT_GitTag%"
IF /I "%LITERT_VERSION:~0,1%"=="v" SET "LITERT_VERSION=%LITERT_VERSION:~1%"

REM Per-platform runtime SHA pin (DLL on Win64, .so on Android).
IF /I "%PLAT%"=="Win64" ( SET "RUNTIME_SHA=%M_LiteRT_Win64Dll_Sha256%" ) ELSE ( SET "RUNTIME_SHA=%M_LiteRT_AndroidSo_Sha256%" )

SET "PYTHON=%ENGINE_ROOT%\Binaries\ThirdParty\Python3\Win64\python.exe"
IF NOT EXIST "%PYTHON%" SET "PYTHON=python"

ECHO.
ECHO #### Verify build artifacts ^(%PLAT%^)
ECHO "%PYTHON%" "%PY%" --plugin-root "%PLUGIN_ROOT%" --platform "%PLAT%" --absl-version "%M_Abseil_Version%" --litert-version "%LITERT_VERSION%" --absl-namespace "%M_Abseil_InlineNamespace%" --runtime-sha "%RUNTIME_SHA%" %VERBOSE%
"%PYTHON%" "%PY%" --plugin-root "%PLUGIN_ROOT%" --platform "%PLAT%" --absl-version "%M_Abseil_Version%" --litert-version "%LITERT_VERSION%" --absl-namespace "%M_Abseil_InlineNamespace%" --runtime-sha "%RUNTIME_SHA%" %VERBOSE%
SET "RC=%ERRORLEVEL%"

IF NOT "%RC%"=="0" ( ECHO #### FAILED ^(exit %RC%^) 1>&2 & ENDLOCAL & EXIT /B %RC% )
ECHO #### DONE
ENDLOCAL & EXIT /B 0
