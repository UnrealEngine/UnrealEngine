@REM Copyright Epic Games, Inc. All Rights Reserved.
@ECHO OFF
SETLOCAL EnableExtensions EnableDelayedExpansion
REM ============================================================================
REM  _Download.bat <url> <dest_file> <expected_sha256> [<cache_dir>]
REM
REM  Fetch <url> to <dest_file> and verify SHA256. Fails closed:
REM    * expected_sha256 == TODO_FILL  -> download, print the ACTUAL sha256, and
REM      FAIL with a message to paste it into VersionManifest.txt (never ship an
REM      unverified blob).
REM    * hash mismatch                 -> if the bad file came from a stale cache or
REM      a corrupt/partial prior download, delete it and re-download ONCE from the
REM      network (unless -offline); a second mismatch FAILS.
REM  Honors %OFFLINE%: never reaches the network; requires a present + valid file
REM  (in <cache_dir> or already at <dest_file>) or fails.
REM ============================================================================
SET "URL=%~1"
SET "DEST=%~2"
SET "WANT=%~3"
SET "CACHE=%~4"
SET "RETRIED="

IF "%WANT%"=="" ( ECHO _Download: usage ^<url^> ^<dest^> ^<sha256^> [cache].>&2 & ENDLOCAL & EXIT /B 2 )

FOR %%F IN ("%DEST%") DO SET "DEST_DIR=%%~dpF"
IF NOT EXIST "%DEST_DIR%" MKDIR "%DEST_DIR%" 2>NUL
REM Synced P4 files are read-only; we overwrite/replace in place and the
REM installer reconciles afterward. Clear the bit so DEL/curl don't fail.
IF EXIST "%DEST%" ATTRIB -R "%DEST%" >NUL 2>&1

FOR %%F IN ("%DEST%") DO SET "FNAME=%%~nxF"
SET "CACHED="
IF NOT "%CACHE%"=="" IF EXIST "%CACHE%\%FNAME%" SET "CACHED=%CACHE%\%FNAME%"

IF EXIST "%DEST%" (
	ECHO   [cache] already present: "%DEST%"
	GOTO :verify
)
IF DEFINED CACHED (
	ECHO   [cache] copying from "%CACHED%"
	COPY /Y "%CACHED%" "%DEST%" >NUL || ( ENDLOCAL & EXIT /B 1 )
	GOTO :verify
)
GOTO :fetch

:fetch
REM Network download (also the retry target after a corrupt-file delete).
IF DEFINED OFFLINE (
	ECHO   [X] -offline set but "%FNAME%" not in cache and not at dest. 1>&2
	ECHO       Warm the cache with an online run first. 1>&2
	ENDLOCAL & EXIT /B 1
)
ECHO   [download] %URL%
WHERE curl >NUL 2>&1 && (
	curl -fL --retry 3 -o "%DEST%" "%URL%" || ( DEL /F "%DEST%" 2>NUL & ECHO   [X] download failed. 1>&2 & ENDLOCAL & EXIT /B 1 )
) || (
	powershell -NoProfile -Command "try { Invoke-WebRequest -Uri '%URL%' -OutFile '%DEST%' -UseBasicParsing } catch { exit 1 }" || ( DEL /F "%DEST%" 2>NUL & ECHO   [X] download failed. 1>&2 & ENDLOCAL & EXIT /B 1 )
)
REM Populate the cache for next time.
IF NOT "%CACHE%"=="" (
	IF NOT EXIST "%CACHE%" MKDIR "%CACHE%" 2>NUL
	COPY /Y "%DEST%" "%CACHE%\%FNAME%" >NUL
)

:verify
REM Compute SHA256 via certutil (always present on Windows).
SET "GOT="
FOR /F "skip=1 tokens=* delims=" %%H IN ('certutil -hashfile "%DEST%" SHA256 2^>NUL') DO (
	IF NOT DEFINED GOT SET "GOT=%%H"
)
REM Strip spaces certutil may insert.
SET "GOT=%GOT: =%"

IF /I "%WANT%"=="TODO_FILL" (
	ECHO.
	ECHO   [X] SHA256 not pinned for this artifact.
	ECHO       Actual sha256 = %GOT%
	ECHO       Paste it into VersionManifest.txt, then re-run. 1>&2
	ENDLOCAL & EXIT /B 1
)

REM On mismatch: a bad file may be a stale cache entry or a corrupt/partial
REM download. Delete it plus any cache copy and re-download ONCE from the network.
REM A second mismatch, or -offline, is a hard fail. (Comments kept OUT of the IF
REM block below: a :: comment inside parentheses breaks cmd's block parsing.)
IF /I NOT "%GOT%"=="%WANT%" (
	IF NOT DEFINED RETRIED IF NOT DEFINED OFFLINE (
		ECHO   [retry] SHA256 mismatch for "%FNAME%"; deleting + re-downloading once.
		DEL /F "%DEST%" 2>NUL
		IF NOT "%CACHE%"=="" DEL /F "%CACHE%\%FNAME%" 2>NUL
		SET "RETRIED=1"
		GOTO :fetch
	)
	ECHO   [X] SHA256 mismatch for "%FNAME%". 1>&2
	ECHO       expected %WANT% 1>&2
	ECHO       actual   %GOT% 1>&2
	ENDLOCAL & EXIT /B 1
)

ECHO   [ok] sha256 verified: %FNAME%
ENDLOCAL & EXIT /B 0
