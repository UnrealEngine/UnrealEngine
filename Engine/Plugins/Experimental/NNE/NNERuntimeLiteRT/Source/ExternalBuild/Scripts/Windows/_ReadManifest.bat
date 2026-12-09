@REM Copyright Epic Games, Inc. All Rights Reserved.
@REM Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
@ECHO OFF
REM ============================================================================
REM  _ReadManifest.bat -- load ..\..\VersionManifest.txt into M_* environment vars.
REM
REM  Single source of truth for tags/SHAs/URLs/toolsets. Every other script CALLs
REM  this instead of hard-coding versions. Keys get '.' -> '_' and an M_ prefix:
REM    LiteRT.GitTag        -> %M_LiteRT_GitTag%
REM    LiteRT.Win64Dll.Url  -> %M_LiteRT_Win64Dll_Url%
REM    Abseil.InlineNamespace -> %M_Abseil_InlineNamespace%
REM
REM  '#' lines and blanks are skipped. Caller must have run with ENABLEDELAYED-
REM  EXPANSION off at the point it reads %M_*% (we EXPORT past ENDLOCAL below).
REM
REM  A value of TODO_FILL is preserved verbatim -- consumers that need the value
REM  (e.g. a SHA256 to verify) must check for it and fail closed.
REM ============================================================================
SETLOCAL EnableExtensions EnableDelayedExpansion

SET "MANIFEST=%~1"
IF "%MANIFEST%"=="" FOR %%I IN ("%~dp0..\..\VersionManifest.txt") DO SET "MANIFEST=%%~fI"

IF NOT EXIST "%MANIFEST%" (
	ECHO Error: version manifest not found: "%MANIFEST%" 1>&2
	ENDLOCAL & EXIT /B 1
)

SET "EXPORTS="
FOR /F "usebackq eol=# tokens=1* delims==" %%K IN ("%MANIFEST%") DO (
	SET "k=%%K"
	SET "v=%%L"
	CALL :trim k
	CALL :trim v
	IF NOT "!k!"=="" (
		SET "k=!k:.=_!"
		SET "EXPORTS=!EXPORTS! & SET ^"M_!k!=!v!^""
	)
)

REM Carry the M_* vars out past ENDLOCAL.
ENDLOCAL %EXPORTS%
EXIT /B 0

:trim
REM Trim leading/trailing spaces from the named variable (in place).
SETLOCAL EnableDelayedExpansion
SET "s=!%~1!"
FOR /F "tokens=* delims= " %%A IN ("!s!") DO SET "s=%%A"
:trim_tail
IF DEFINED s IF "!s:~-1!"==" " SET "s=!s:~0,-1!" & GOTO :trim_tail
ENDLOCAL & SET "%~1=%s%"
GOTO :eof
