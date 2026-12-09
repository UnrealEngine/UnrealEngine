@REM Copyright Epic Games, Inc. All Rights Reserved.
@REM Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
@ECHO OFF
REM DisableDelayedExpansion (explicit -- SETLOCAL otherwise inherits): the
REM source/work-dir path arguments must survive verbatim. Only the tag-scrub
REM block re-enables delayed expansion, inside its own SETLOCAL scope.
SETLOCAL EnableExtensions DisableDelayedExpansion
REM ============================================================================
REM  _BuildHostFlatc.bat <litert_src> <work_dir>
REM
REM  Build a HOST flatc.exe and leave it at <work_dir>\host-tools\bin\flatc.exe.
REM
REM  Console cross-compiles must NOT build the flatbuffers `flatc` TARGET with the
REM  target toolchain -- it would emit a target binary that can't run on the Windows
REM  host to generate schema headers. So we build a host flatc once, natively
REM  (x64 MSVC), and every console build requires it via TFLITE_HOST_TOOLS_DIR.
REM  Idempotent: skips only when the staged exe RUNS and its stamp matches the
REM  manifest's LiteRT tag (the work dir outlives version bumps, so runnability
REM  alone proves operability, not provenance). Not concurrency-safe: the
REM  orchestrator calls this once, serially, before any console build.
REM ============================================================================
IF "%~1"=="" ( ECHO _BuildHostFlatc: usage ^<litert_src^> ^<work_dir^>.>&2 & ENDLOCAL & EXIT /B 2 )
IF "%~2"=="" ( ECHO _BuildHostFlatc: usage ^<litert_src^> ^<work_dir^>.>&2 & ENDLOCAL & EXIT /B 2 )
SET "LITERT_SRC=%~1"
SET "WORK=%~2"
IF NOT EXIST "%LITERT_SRC%\tflite\CMakeLists.txt" (
	ECHO   [X] not a LiteRT source tree ^(missing tflite\CMakeLists.txt^): "%LITERT_SRC%". 1>&2
	ENDLOCAL & EXIT /B 2
)
REM The stamp ties the staged exe to the manifest tag current when it was
REM built; the orchestrator's clone step pins the source tree to that tag (a
REM standalone run against an unrelated tree is outside this check). An
REM empty tag must fail here: `ECHO %%empty%%` would poison the stamp with
REM "ECHO is off." and permanently disable the skip path.
REM NB: the || fires only if the CALL runs and fails (a false IF is inert to
REM || -- empirically verified); _ReadManifest.bat prints its own diagnostic.
IF NOT DEFINED M_LiteRT_GitTag CALL "%~dp0_ReadManifest.bat" || ( ENDLOCAL & EXIT /B 1 )
IF NOT DEFINED M_LiteRT_GitTag ( ECHO   [X] VersionManifest did not define the LiteRT tag. 1>&2 & ENDLOCAL & EXIT /B 1 )
REM The tag is expanded into unquoted ECHO/redirect statements below, which a
REM cmd metacharacter would split, and into quoted comparisons, which a double
REM quote would break; fail closed on both (the scrub probe runs under delayed
REM expansion, which keeps the characters inert).
SETLOCAL EnableDelayedExpansion
SET "TAG_SCRUB=!M_LiteRT_GitTag!"
REM NB the quoted "^" DOES survive as a one-caret needle on this line and the
REM scrub catches ^ (empirically verified; "^^" would produce a two-caret
REM needle that never matches).
FOR %%C IN ("&" "|" "<" ">" "^" "(" ")") DO SET "TAG_SCRUB=!TAG_SCRUB:%%~C=!"
SET "TAG_SCRUB=!TAG_SCRUB:"=!"
IF NOT "!TAG_SCRUB!"=="!M_LiteRT_GitTag!" ( ECHO   [X] LiteRT tag contains a cmd metacharacter -- unsupported. 1>&2 & ENDLOCAL & ENDLOCAL & EXIT /B 1 )
ENDLOCAL

SET "HOST_TOOLS=%WORK%\host-tools"
SET "FLATC=%HOST_TOOLS%\bin\flatc.exe"
SET "FLATC_STAMP=%HOST_TOOLS%\bin\flatc.stamp"
SET "FLATC_OK="
SET "STAMP="
REM NB the IF EXIST guard on this single-line redirect works: the redirect is
REM attached to the guarded command and never opens a missing file when the IF
REM is false (empirically verified -- no stderr line, ERRORLEVEL stays 0).
IF EXIST "%FLATC_STAMP%" SET /P STAMP=<"%FLATC_STAMP%"
IF EXIST "%FLATC%" (
	"%FLATC%" --version >NUL 2>&1 && SET "FLATC_OK=1"
)
IF DEFINED FLATC_OK IF "%STAMP%"=="%M_LiteRT_GitTag%" (
	ECHO   [skip] host flatc already at "%FLATC%" ^(%M_LiteRT_GitTag%^)
	ENDLOCAL & EXIT /B 0
)

SET "HOSTBUILD=%WORK%\host-flatc-build"
REM Skip vcvarsall when the caller already initialized a VS env (nested calls
REM re-append PATH/INCLUDE/LIB until cmd's line-length limit breaks). An
REM inherited env must already target x64 -- the flatc link consumes its LIB.
REM NB the || on the CALL fires only if the CALL runs and fails -- a false IF
REM is inert to ||, regardless of prior ERRORLEVEL (empirically verified).
IF DEFINED VSCMD_VER IF /I NOT "%VSCMD_ARG_TGT_ARCH%"=="x64" ( ECHO   [X] the inherited VS environment targets "%VSCMD_ARG_TGT_ARCH%", not x64 -- use an x64 developer prompt. 1>&2 & ENDLOCAL & EXIT /B 1 )
IF NOT DEFINED VSCMD_VER IF NOT DEFINED VCVARSALL_PATH ( ECHO   [X] VCVARSALL_PATH not set -- run via BuildAndInstallLiteRT.bat ^(preflight exports it^) or set it. 1>&2 & ENDLOCAL & EXIT /B 1 )
IF NOT DEFINED VSCMD_VER CALL "%VCVARSALL_PATH%" x64 || ( ENDLOCAL & EXIT /B 1 )
REM Neutralize ambient compiler/linker injection (CMake env hooks + MSVC's
REM CL/LINK vars -- a shell prepared for another toolchain leaks through them)
REM and pin the x64 host cl.exe so "native MSVC host build" is mechanically true.
FOR %%V IN (CC CXX CFLAGS CXXFLAGS LDFLAGS CL _CL_ LINK _LINK_ CMAKE_TOOLCHAIN_FILE CMAKE_GENERATOR CMAKE_GENERATOR_PLATFORM CMAKE_GENERATOR_TOOLSET CMAKE_GENERATOR_INSTANCE) DO SET "%%V="
REM An env lacking the C++ toolset leaves this root undefined -- HOST_CL below
REM would then resolve CWD-relative.
IF NOT DEFINED VCToolsInstallDir ( ECHO   [X] the VS environment does not define VCToolsInstallDir -- install the C++ toolset or use a full x64 developer prompt. 1>&2 & ENDLOCAL & EXIT /B 1 )
SET "HOST_CL=%VCToolsInstallDir%bin\Hostx64\x64\cl.exe"
IF NOT EXIST "%HOST_CL%" ( ECHO   [X] x64 host cl.exe not found: "%HOST_CL%". 1>&2 & ENDLOCAL & EXIT /B 1 )

REM Configure the tflite tree natively just far enough to build the flatc target.
REM --fresh: discard any stale cache wholesale (previous compilers, flags, or a
REM leftover FETCHCONTENT_FULLY_DISCONNECTED=ON that blocks every download).
REM Needs CMake >= 3.24 -- covered by the preflight's manifest CMake.MinVersion floor.
cmake --fresh -G Ninja -S "%LITERT_SRC%\tflite" -B "%HOSTBUILD%" ^
	"-DCMAKE_C_COMPILER:FILEPATH=%HOST_CL:\=/%" ^
	"-DCMAKE_CXX_COMPILER:FILEPATH=%HOST_CL:\=/%" ^
	-DCMAKE_BUILD_TYPE=Release ^
	-DCMAKE_POLICY_VERSION_MINIMUM=3.5 ^
	-DTFLITE_ENABLE_XNNPACK=OFF -DTFLITE_ENABLE_GPU=OFF || ( ENDLOCAL & EXIT /B 1 )

cmake --build "%HOSTBUILD%" --target flatc || ( ENDLOCAL & EXIT /B 1 )

REM Locate the produced flatc.exe and stage it. NB: use `dir /b /s /a:-d` to find
REM the ACTUAL file -- `FOR /R <dir> %%F IN (flatc.exe)` does NOT search; with a
REM non-wildcard name it just joins it onto every subdir and returns the first
REM (nonexistent) path, so the copy would fail. More than one hit = refuse to guess.
SET "FOUND="
SET "FOUND_MULTIPLE="
FOR /F "delims=" %%F IN ('dir /b /s /a:-d "%HOSTBUILD%\flatc.exe" 2^>NUL') DO (
	IF DEFINED FOUND SET "FOUND_MULTIPLE=1"
	IF NOT DEFINED FOUND SET "FOUND=%%F"
)
IF DEFINED FOUND_MULTIPLE (
	ECHO   [X] multiple flatc.exe outputs under "%HOSTBUILD%". 1>&2
	ENDLOCAL & EXIT /B 1
)
IF NOT DEFINED FOUND (
	ECHO   [X] flatc.exe not found after build. 1>&2
	ENDLOCAL & EXIT /B 1
)
IF NOT EXIST "%HOST_TOOLS%\bin" MKDIR "%HOST_TOOLS%\bin" 2>NUL
COPY /Y "%FOUND%" "%FLATC%" >NUL || ( ECHO   [X] failed to copy host flatc: "%FOUND%" -^> "%FLATC%". 1>&2 & ENDLOCAL & EXIT /B 1 )
REM Run the STAGED copy -- relocation is part of what must work. The DEL is
REM best-effort hygiene only: the skip check re-probes runnability every run,
REM so a broken stage that survives the delete cannot short-circuit it.
"%FLATC%" --version >NUL 2>&1 || (
	DEL /Q "%FLATC%" 2>NUL
	ECHO   [X] staged host flatc does not run: "%FLATC%". 1>&2
	ENDLOCAL & EXIT /B 1
)
REM Redirect failures don't stop the script on their own; verify the stamp
REM (exact line, /X -- the skip path compares for equality) or every future
REM run silently loses the skip and rebuilds from scratch.
> "%FLATC_STAMP%" ECHO %M_LiteRT_GitTag%
FINDSTR /X /C:"%M_LiteRT_GitTag%" "%FLATC_STAMP%" >NUL 2>&1 || ( ECHO   [X] failed to write "%FLATC_STAMP%". 1>&2 & ENDLOCAL & EXIT /B 1 )
ECHO   [ok] host flatc -^> "%FLATC%" ^(%M_LiteRT_GitTag%^)
ENDLOCAL & EXIT /B 0
