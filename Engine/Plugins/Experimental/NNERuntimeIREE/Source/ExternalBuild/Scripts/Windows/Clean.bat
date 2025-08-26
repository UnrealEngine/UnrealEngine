@ECHO off
SETLOCAL

::
:: This script removes all the content of the folder WORKING_DIR.
::
:: PLEASE BE CAREFUL WITH THIS!
::

CALL "%~dp0_ParseArgs.bat" %* || EXIT /B %ERRORLEVEL%

ECHO:
ECHO Working dir: "%WORKING_DIR%"
ECHO:

SET "EMPTY_DIR=E:\empty"

MKDIR "%EMPTY_DIR%"
robocopy "%EMPTY_DIR%" "%WORKING_DIR%" /MIR /R:0 /W:0 /MT:64 /XJ /NJH /NJS /NP /NDL /NFL /LOG:NUL
IF ERRORLEVEL 8 GOTO :fail

RMDIR "%EMPTY_DIR%"

ECHO Successfully removed build dir, bye!
EXIT /B 0

:fail
ECHO.

if EXIST "%EMPTY_DIR%" (
	RMDIR "%EMPTY_DIR%"
)

ECHO Clean script failed. Exiting 1>&2
ENDLOCAL & EXIT /B 1