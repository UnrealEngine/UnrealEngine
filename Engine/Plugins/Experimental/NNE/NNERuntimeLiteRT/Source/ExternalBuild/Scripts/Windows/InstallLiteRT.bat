@REM Copyright Epic Games, Inc. All Rights Reserved.
@REM Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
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
REM    Platform=<name>   ReconcileDir=<dir>   ReconcileFile=<file>
REM    Copy=<src>|<dst>  BuildInfo=<file>
REM  ReconcileFile is exact-file and add/edit ONLY (never -d): used where the
REM  deliverable sits beside submitted binaries, so a directory reconcile could
REM  open unintended deletes in an incomplete workspace.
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
REM Reconcile targets are accumulated to temp files (one path per line) to dodge
REM batch's quoting/delayed-expansion traps when building a list across loops.
REM Dirs and exact files are kept separate: dirs reconcile with -d (deletes
REM allowed via RECONCILE_DELETE), files reconcile add/edit only.
SET "RECON_FILE=%ARTIFACTS%\_reconcile_dirs.txt"
IF EXIST "%RECON_FILE%" DEL "%RECON_FILE%" 2>NUL
TYPE NUL > "%RECON_FILE%"
SET "RECON_FILES_FILE=%ARTIFACTS%\_reconcile_files.txt"
IF EXIST "%RECON_FILES_FILE%" DEL "%RECON_FILES_FILE%" 2>NUL
TYPE NUL > "%RECON_FILES_FILE%"

ECHO.
ECHO #### LiteRT install
ECHO   Artifacts: "%ARTIFACTS%"   Dry run: %DRY_RUN%

REM Process only the manifests of platforms requested THIS invocation, so a
REM manifest of an UNRELATED platform (e.g. a TPS-gated vendor set from an
REM earlier run) never rides into this install's reconcile. Scope is by
REM platform name, not freshness: manifests are the build->install handoff,
REM so an in-scope manifest from an earlier -build run is consumed by design.
SET "SCOPE_LIST=%PLATFORM_LIST%"
IF DEFINED BUILD_WIN64 SET "SCOPE_LIST=%SCOPE_LIST% Win64"
IF DEFINED BUILD_ANDROID SET "SCOPE_LIST=%SCOPE_LIST% Android"
IF DEFINED BUILD_AOTHOST SET "SCOPE_LIST=%SCOPE_LIST% AotHost"
IF DEFINED BUILD_AOTHOST_QUALCOMM SET "SCOPE_LIST=%SCOPE_LIST% AotHostQualcomm"
SET "SKIPPED_MANIFESTS="
SET "PROCESSED_MANIFESTS=0"
FOR /D %%D IN ("%ARTIFACTS%\*") DO IF EXIST "%%D\artifact_manifest.txt" (
	SET "IN_SCOPE="
	FOR %%S IN (%SCOPE_LIST%) DO IF /I "%%S"=="%%~nxD" SET "IN_SCOPE=1"
	IF DEFINED IN_SCOPE (
		SET /A PROCESSED_MANIFESTS+=1
		CALL :read_manifest "%%D\artifact_manifest.txt" || GOTO :fail
	) ELSE (
		SET "SKIPPED_MANIFESTS=!SKIPPED_MANIFESTS! %%~nxD"
	)
)
IF DEFINED SKIPPED_MANIFESTS ECHO   [warn] manifests out of scope for this invocation ^(not installed^):%SKIPPED_MANIFESTS%

SET "RECON_EMPTY=1"
FOR %%Z IN ("%RECON_FILE%") DO IF %%~zZ GTR 0 SET "RECON_EMPTY="
FOR %%Z IN ("%RECON_FILES_FILE%") DO IF %%~zZ GTR 0 SET "RECON_EMPTY="
REM ZERO in-scope manifests while out-of-scope ones exist is almost certainly
REM a bare -install after a -platform build (default scope is Win64): fail
REM with the remedy instead of exiting green. Keyed on the manifests, not on
REM this run's flags: an in-scope manifest that yields no reconcile entries
REM (a flat-stage manifest) is a legitimate no-op install, with or without
REM -aot-stage-dir on this invocation.
IF %PROCESSED_MANIFESTS% EQU 0 IF DEFINED SKIPPED_MANIFESTS (
	ECHO   [X] nothing in scope to install, but out-of-scope manifests exist:%SKIPPED_MANIFESTS% -- name them with -platform. 1>&2
	DEL "%RECON_FILE%" "%RECON_FILES_FILE%" 2>NUL
	GOTO :fail
)
IF DEFINED RECON_EMPTY (
	ECHO   [warn] no ReconcileDir/ReconcileFile entries found across manifests; nothing to install.
	DEL "%RECON_FILE%" "%RECON_FILES_FILE%" 2>NUL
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
FOR /F "usebackq delims=" %%R IN ("%RECON_FILES_FILE%") DO IF NOT EXIST "%%R" ( ECHO   [X] reconcile file does not exist: %%R 1>&2 & SET "RECON_BAD=1" )
IF DEFINED RECON_BAD ( ECHO   [X] install aborted: a recorded deliverable is missing. 1>&2 & GOTO :fail )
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
	ECHO   [dry-run] would reconcile these exact files ^(add/edit only^):
	FOR /F "usebackq delims=" %%R IN ("%RECON_FILES_FILE%") DO ECHO       %%R
	DEL "%RECON_FILE%" "%RECON_FILES_FILE%" 2>NUL
	GOTO :done
)
CALL :p4_reconcile || GOTO :fail
DEL "%RECON_FILE%" "%RECON_FILES_FILE%" 2>NUL

:done
ECHO.
ECHO #### LiteRT install: DONE
ENDLOCAL & EXIT /B 0


REM ===========================================================================
:read_manifest
REM   Parse one artifact manifest into RECON_FILE / RECON_FILES_FILE / copies.
REM   Arg: manifest path.
REM ===========================================================================
SET "MF=%~1"
ECHO.
ECHO   ---- manifest: "%MF%"
FOR /F "usebackq eol=# tokens=1* delims==" %%K IN ("%MF%") DO (
	IF /I "%%K"=="Platform"      ECHO        platform: %%L
	IF /I "%%K"=="ReconcileDir"  >>"%RECON_FILE%" ECHO %%L
	IF /I "%%K"=="ReconcileFile" >>"%RECON_FILES_FILE%" ECHO %%L
	IF /I "%%K"=="BuildInfo"     CALL :add_reconcile_file "%%L"
	IF /I "%%K"=="Copy"          ( CALL :do_copy "%%L" || EXIT /B 1 )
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
	ECHO        [dry-run] copy "%SRC%" -^> "%DST%"
	EXIT /B 0
)
IF NOT EXIST "%DST%" MKDIR "%DST%" 2>NUL
FOR %%F IN ("%SRC%") DO robocopy "%%~dpF" "%DST%" "%%~nxF" %ROBO% >NUL
CALL :robo_ok %ERRORLEVEL% || ( ECHO       failed copy: "%SRC%" -^> "%DST%" 1>&2 & EXIT /B 1 )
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
REM Exact-file targets: add/edit only, deliberately never -d -- these sit beside
REM submitted binaries a directory reconcile could mark for delete.
FOR /F "usebackq delims=" %%R IN ("%RECON_FILES_FILE%") DO (
	ECHO   [p4] reconcile ^(file^) %%R
	p4 reconcile -a -e -c %CL% "%%R" || ( ECHO   [X] reconcile failed for %%R 1>&2 & EXIT /B 1 )
)
ECHO   [p4] changelist #%CL% ready ^(pending^).
EXIT /B 0


:fail
ECHO. 1>&2
ECHO #### LiteRT install FAILED. 1>&2
ENDLOCAL & EXIT /B 1
