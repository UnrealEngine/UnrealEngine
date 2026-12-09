@REM Copyright Epic Games, Inc. All Rights Reserved.
@REM Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
@ECHO OFF
SETLOCAL EnableExtensions EnableDelayedExpansion
REM ============================================================================
REM  GenerateQualcommSocTable.bat [-verify] -- (re)generate the Qualcomm staged
REM  SoC table header the runtime and the cook consume: the LiteRT compiler's own
REM  kSocInfos table (litert\vendors\qualcomm\core\schema\soc_table.cc in the
REM  pinned LiteRT clone -- its only source), filtered to the Hexagon architectures
REM  with a Skel+Stub pair staged under
REM  Binaries\ThirdParty\NNELiteRTNpuQualcomm\Android\arm64-v8a.
REM
REM  Default : rewrite the generated header (needs the pinned clone at
REM            <plugin>\Intermediate\LiteRTExternalBuild\litert-org; run after a
REM            LiteRT re-pin or after adding/removing a Skel+Stub pair), then p4
REM            reconcile it into your CL.
REM  -verify : compare and touch nothing -- the drift guard wired into
REM            VerifyArtifacts.bat AndroidQualcomm (clone optional; compared
REM            only when present and at the pinned commit).
REM            The header's LiteRT pin is checked against the manifest in both modes.
REM ============================================================================

SET "VERIFY="
FOR %%A IN (%*) DO (
	IF /I "%%~A"=="-verify" ( SET "VERIFY=--verify" ) ELSE IF /I "%%~A"=="-help" ( GOTO :usage ) ELSE IF /I "%%~A"=="-h" ( GOTO :usage ) ELSE (
		ECHO [X] GenerateQualcommSocTable: unknown argument "%%~A" 1>&2
		ENDLOCAL & EXIT /B 1
	)
)

CALL "%~dp0_ReadManifest.bat" || EXIT /B 1

FOR %%I IN ("%~dp0..\..\..\..")                 DO SET "PLUGIN_ROOT=%%~fI"
FOR %%I IN ("%~dp0..\..\..\..\..\..\..\..")     DO SET "ENGINE_ROOT=%%~fI"
SET "BINARIES=%PLUGIN_ROOT%\Binaries\ThirdParty\NNELiteRTNpuQualcomm\Android\arm64-v8a"
SET "UPL=%PLUGIN_ROOT%\Source\ThirdParty\NNELiteRTNpuQualcomm\NNELiteRTNpuQualcomm_UPL.xml"
SET "OUT=%PLUGIN_ROOT%\Source\NNERuntimeLiteRT\Private\NNERuntimeLiteRTNpuQualcommSocTable.h"
SET "CLONE=%PLUGIN_ROOT%\Intermediate\LiteRTExternalBuild\litert-org"
SET "PY=%~dp0generate_qualcomm_soc_table.py"

REM Prefer the engine's bundled Python; fall back to PATH.
CALL "%ENGINE_ROOT%\Source\ThirdParty\Python3\PythonVersions.bat" Win64 >NUL 2>&1
SET "PYTHON=%PYTHON_EXE%"
IF NOT EXIST "%PYTHON%" SET "PYTHON=python"

REM The clone is usable only at the pinned commit: generate mode fails closed on a stale clone or an
REM unpinned manifest; verify mode then skips the compiler-table comparison and says so.
REM CLONE_ARGS deliberately uses unquoted SET: the value embeds quotes around the path.
SET "CLONE_ARGS="
SET "CLONE_STATE=absent"
SET "CLONE_HEAD="
IF EXIST "%CLONE%\litert\vendors\qualcomm\core\schema\soc_table.cc" (
	SET "CLONE_STATE=stale"
	IF /I NOT "%M_LiteRT_GitCommitSha%"=="TODO_FILL" (
		SET "PIN_FULL="
		FOR /F "usebackq delims=" %%H IN (`git -C "%CLONE%" rev-parse HEAD 2^>NUL`) DO SET "CLONE_HEAD=%%H"
		FOR /F "usebackq delims=" %%H IN (`git -C "%CLONE%" rev-parse "%M_LiteRT_GitCommitSha%" 2^>NUL`) DO SET "PIN_FULL=%%H"
		IF DEFINED CLONE_HEAD IF "!CLONE_HEAD!"=="!PIN_FULL!" SET "CLONE_STATE=pinned"
	)
)
IF "!CLONE_STATE!"=="pinned" (
	SET CLONE_ARGS=--source-clone "%CLONE%"
) ELSE IF DEFINED VERIFY (
	ECHO   [info] LiteRT clone at "%CLONE%" is !CLONE_STATE!; compiler SoC-table comparison skipped.
) ELSE IF "!CLONE_STATE!"=="absent" (
	ECHO [X] pinned LiteRT clone not found at "%CLONE%". The prebuilt Win64/Android path never clones; run a from-source target once, e.g. BuildAndInstallLiteRT.bat -platform AotHost -build. 1>&2 & ENDLOCAL & EXIT /B 1
) ELSE (
	ECHO [X] clone at "%CLONE%" is not at the pinned LiteRT commit %M_LiteRT_GitCommitSha% ^(HEAD "!CLONE_HEAD!"; an empty HEAD means git could not read the clone; a TODO_FILL pin counts as unpinned^). 1>&2 & ENDLOCAL & EXIT /B 1
)

REM The manifest pin is compared against the committed header in both modes; an unpinned manifest passes nothing.
SET "PIN_ARGS="
IF /I NOT "%M_LiteRT_GitCommitSha%"=="TODO_FILL" SET PIN_ARGS=--litert-tag "%M_LiteRT_GitTag%" --litert-commit "%M_LiteRT_GitCommitSha%"

ECHO.
IF DEFINED VERIFY ( ECHO #### Verify Qualcomm staged SoC table ) ELSE ( ECHO #### Generate Qualcomm staged SoC table ^(%M_LiteRT_GitTag%^) )

REM Default mode rewrites a synced (read-only) P4 file in place; clear the bit.
IF NOT DEFINED VERIFY attrib -R "%OUT%" >NUL 2>&1

"%PYTHON%" "%PY%" --binaries "%BINARIES%" --upl "%UPL%" --out "%OUT%" !CLONE_ARGS! !PIN_ARGS! %VERIFY%
SET "RC=!errorlevel!"

IF %RC% neq 0 ( ECHO #### FAILED ^(exit %RC%^) 1>&2 & ENDLOCAL & EXIT /B %RC% )
IF NOT DEFINED VERIFY ECHO   [next] p4 reconcile NNERuntimeLiteRTNpuQualcommSocTable.h into your CL.
ECHO #### DONE
ENDLOCAL & EXIT /B 0

:usage
ECHO Usage: GenerateQualcommSocTable.bat [-verify^|-help]
ECHO   (default)  regenerate NNERuntimeLiteRTNpuQualcommSocTable.h from the compiler SoC table in the pinned clone and the staged binaries
ECHO   -verify    compare against the committed header and the UPL; change nothing
ENDLOCAL & EXIT /B 0
