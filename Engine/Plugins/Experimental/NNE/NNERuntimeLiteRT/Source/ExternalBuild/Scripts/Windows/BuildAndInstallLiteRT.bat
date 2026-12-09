@REM Copyright Epic Games, Inc. All Rights Reserved.
@REM Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
@ECHO OFF
REM DisableDelayedExpansion (explicit -- SETLOCAL otherwise inherits the
REM interactive shell's state): the front door must hand _ParseArgs its
REM arguments verbatim; a delayed-ON context would eat '!' at the CALL line.
SETLOCAL EnableExtensions DisableDelayedExpansion
REM ============================================================================
REM  BuildAndInstallLiteRT.bat -- one-click front door for the NNERuntimeLiteRT
REM  third-party build/install pipeline. Parse args once, preflight, then run the
REM  build and/or install phases with the same parsed configuration.
REM
REM  Examples:
REM    BuildAndInstallLiteRT.bat                     :: Win64 only, build + install
REM    BuildAndInstallLiteRT.bat -platform All       :: Win64 + Android + consoles
REM    BuildAndInstallLiteRT.bat -platform Auto      :: Win64 + consoles (no Android)
REM    BuildAndInstallLiteRT.bat -platform "<console names>" -build
REM    BuildAndInstallLiteRT.bat -install -dry-run
REM    BuildAndInstallLiteRT.bat -help
REM ============================================================================

REM Parse arguments once; all sub-scripts inherit the exported config.
CALL "%~dp0_ParseArgs.bat" %*
REM NB: do NOT name this RC -- CMake/MSVC treat %RC% as the resource-compiler path
REM and it leaks into the child BuildCMakeLib (RC=0 -> CMAKE_RC_COMPILER error).
SET "PARSE_RC=%ERRORLEVEL%"
IF "%PARSE_RC%"=="10" ( ENDLOCAL & EXIT /B 0 )
IF NOT "%PARSE_RC%"=="0" ( ENDLOCAL & EXIT /B %PARSE_RC% )

REM Validate the toolchain for the requested targets before anything long runs.
CALL "%~dp0_Preflight.bat" || GOTO :fail

IF DEFINED DO_BUILD (
	CALL "%~dp0BuildLiteRT.bat" || GOTO :fail
)

IF DEFINED DO_INSTALL (
	CALL "%~dp0InstallLiteRT.bat" || GOTO :fail
)

ECHO.
ECHO All done.
ENDLOCAL & EXIT /B 0

:fail
ECHO. 1>&2
ECHO BuildAndInstallLiteRT failed. 1>&2
ENDLOCAL & EXIT /B 1
