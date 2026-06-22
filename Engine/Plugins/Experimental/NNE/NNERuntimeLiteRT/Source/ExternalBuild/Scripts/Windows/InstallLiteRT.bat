@REM Copyright Epic Games, Inc. All Rights Reserved.
@ECHO OFF
SETLOCAL EnableExtensions EnableDelayedExpansion
REM ============================================================================
REM  InstallLiteRT.bat -- stage built artifacts + (optionally) open a Perforce CL.
REM
REM  Consumes the per-platform artifact manifests written by BuildLiteRT.bat /
REM  each console BuildWindows.bat (under %WORKING_DIR%\Artifacts\<P>\). The
REM  installer itself holds NO platform-specific paths -- everything it touches
REM  comes from a manifest. This keeps the (non-NDA) base installer free of
REM  console names.
REM
REM  Per-manifest grammar (see BuildLiteRT.bat :manifest_begin):
REM    Platform=<name>   ReconcileDir=<dir>   Copy=<src>|<dst>   BuildInfo=<file>
REM
REM  P4 behavior:
REM    default            create/reuse a CL, reconcile (-a -e -d) the dirs
REM    -stage-only/-no-p4 copy only; skip P4
REM    -require-p4        fail if no reachable workspace (else warn + skip)
REM    -dry-run           print copies + would-open files; no writes, no P4
REM ============================================================================
IF NOT DEFINED ARGS_PARSED ( CALL "%~dp0_ParseArgs.bat" %* || EXIT /B 1 )

SET "ARTIFACTS=%WORKING_DIR%\Artifacts"
IF NOT EXIST "%ARTIFACTS%" (
	REM Under -dry-run the build phase is previewed, not run, so it writes no
	REM artifact manifests; "nothing to preview" is the honest result, not an error.
	IF DEFINED DRY_RUN ( ECHO   [dry-run] nothing built this run; nothing to install-preview. & ENDLOCAL & EXIT /B 0 )
	ECHO Error: no artifacts at "%ARTIFACTS%" -- run the build phase first.>&2
	ENDLOCAL & EXIT /B 1
)

SET "ROBO=/NFL /NDL /NJH /NJS /NP /A-:R"
REM Reconcile targets are accumulated to a temp file (one dir per line) to dodge
REM batch's quoting/delayed-expansion traps when building a list across loops.
SET "RECON_FILE=%ARTIFACTS%\_reconcile_dirs.txt"
IF EXIST "%RECON_FILE%" DEL "%RECON_FILE%" 2>NUL
TYPE NUL > "%RECON_FILE%"

ECHO.
ECHO #### LiteRT install
ECHO   Artifacts: "%ARTIFACTS%"   Dry run: %DRY_RUN%

REM Process every manifest.
FOR /D %%D IN ("%ARTIFACTS%\*") DO (
	IF EXIST "%%D\artifact_manifest.txt" CALL :read_manifest "%%D\artifact_manifest.txt" || GOTO :fail
)

FOR %%Z IN ("%RECON_FILE%") DO IF %%~zZ EQU 0 (
	ECHO   [warn] no ReconcileDir entries found across manifests; nothing to install.
	DEL "%RECON_FILE%" 2>NUL
	ENDLOCAL & EXIT /B 0
)

REM Validate the reconcile targets exist. A recorded home that is missing means
REM the build produced nothing there, so the install would commit nothing for it.
REM The build writes artifacts in place and VerifyArtifacts already proved the
REM files are present, so an existence check suffices here. Inline, not a CALL
REM (a forward CALL between the manifest loop and its :read_manifest target
REM derails cmd's label scan); "dir\." is a footgun-free directory test.
SET "RECON_BAD="
FOR /F "usebackq delims=" %%R IN ("%RECON_FILE%") DO IF NOT EXIST "%%R\." ( ECHO   [X] reconcile target does not exist: %%R 1>&2 & SET "RECON_BAD=1" )
IF DEFINED RECON_BAD ( ECHO   [X] install aborted: a recorded deliverable home is missing. 1>&2 & GOTO :fail )
ECHO   [ok] reconcile targets verified ^(all exist^).

REM Perforce.
IF NOT DEFINED P4_ENABLED (
	ECHO   [skip] P4 disabled ^(-stage-only/-no-p4^); artifacts are staged in the tree.
	GOTO :done
)
IF DEFINED DRY_RUN (
	ECHO.
	ECHO   [dry-run] would reconcile these dirs into a changelist:
	FOR /F "usebackq delims=" %%R IN ("%RECON_FILE%") DO ECHO       %%R
	DEL "%RECON_FILE%" 2>NUL
	GOTO :done
)
CALL :p4_reconcile || GOTO :fail
DEL "%RECON_FILE%" 2>NUL

:done
ECHO.
ECHO #### LiteRT install: DONE
ENDLOCAL & EXIT /B 0


REM ===========================================================================
:read_manifest
REM   Parse one artifact manifest into RECON_FILE / copies. Arg: manifest path.
REM ===========================================================================
SET "MF=%~1"
ECHO.
ECHO   ---- manifest: "%MF%"
FOR /F "usebackq eol=# tokens=1* delims==" %%K IN ("%MF%") DO (
	IF /I "%%K"=="Platform"     ECHO        platform: %%L
	IF /I "%%K"=="ReconcileDir" >>"%RECON_FILE%" ECHO %%L
	IF /I "%%K"=="BuildInfo"    CALL :add_reconcile_file "%%L"
	IF /I "%%K"=="Copy"         CALL :do_copy "%%L"
)
EXIT /B 0

:add_reconcile_file
REM A file's parent dir is the reconcile unit.
FOR %%F IN ("%~1") DO >>"%RECON_FILE%" ECHO %%~dpF
EXIT /B 0

:do_copy
REM Copy=<src>|<dst>  -- split on '|'.
SET "PAIR=%~1"
FOR /F "tokens=1* delims=|" %%A IN ("%PAIR%") DO ( SET "SRC=%%A" & SET "DST=%%B" )
IF DEFINED DRY_RUN (
	ECHO        [dry-run] copy "%SRC%" -> "%DST%"
	EXIT /B 0
)
IF NOT EXIST "%DST%" MKDIR "%DST%" 2>NUL
FOR %%F IN ("%SRC%") DO robocopy "%%~dpF" "%DST%" "%%~nxF" %ROBO% >NUL
CALL :robo_ok %ERRORLEVEL% || EXIT /B 1
EXIT /B 0

:robo_ok
REM robocopy exit < 8 == success.
IF %~1 GEQ 8 ( ECHO   [X] robocopy failed ^(code %~1^). 1>&2 & EXIT /B 1 )
EXIT /B 0


REM ===========================================================================
:p4_reconcile
REM ===========================================================================
WHERE p4 >NUL 2>&1 || (
	IF DEFINED REQUIRE_P4 ( ECHO   [X] -require-p4 but p4 not found. 1>&2 & EXIT /B 1 )
	ECHO   [warn] p4 not found; staged only.
	EXIT /B 0
)
p4 -G info >NUL 2>&1 || (
	IF DEFINED REQUIRE_P4 ( ECHO   [X] -require-p4 but P4 server unreachable. 1>&2 & EXIT /B 1 )
	ECHO   [warn] P4 server unreachable; staged only.
	EXIT /B 0
)
REM Check for a valid ticket non-interactively. Do NOT fall back to a bare
REM `p4 login` (it prompts for a password and would hang a CI/non-interactive
REM run); fail closed with guidance instead.
p4 login -s >NUL 2>&1 || (
	ECHO   [X] No valid Perforce ticket. Run "p4 login" first, then re-run ^(or use -stage-only^). 1>&2
	EXIT /B 1
)

SET "CL=%P4_CL%"
IF NOT DEFINED CL (
	FOR /F "tokens=2" %%C IN ('p4 --field "Description=%P4_DESC%" --field "Files=" change -o ^| p4 change -i ^| findstr /r "^Change [0-9][0-9]*"') DO SET "CL=%%C"
	ECHO   [p4] created changelist #!CL!
) ELSE (
	ECHO   [p4] reusing changelist #%CL%
)
IF NOT DEFINED CL ( ECHO   [X] could not obtain a changelist. 1>&2 & EXIT /B 1 )

SET "DELFLAG=-d"
IF NOT DEFINED RECONCILE_DELETE SET "DELFLAG="

FOR /F "usebackq delims=" %%R IN ("%RECON_FILE%") DO (
	ECHO   [p4] reconcile %%R
	p4 reconcile -a -e %DELFLAG% -c %CL% "%%R\..." || ( ECHO   [X] reconcile failed for %%R 1>&2 & EXIT /B 1 )
)
ECHO   [p4] changelist #%CL% ready ^(pending^).
EXIT /B 0


:fail
ECHO. 1>&2
ECHO #### LiteRT install FAILED. 1>&2
ENDLOCAL & EXIT /B 1
