@REM Copyright Epic Games, Inc. All Rights Reserved.
@ECHO OFF
REM DisableDelayedExpansion (explicit -- SETLOCAL otherwise inherits): no !var!
REM here, and the source/work-dir path arguments must survive verbatim.
SETLOCAL EnableExtensions DisableDelayedExpansion
REM ============================================================================
REM  _BuildHostFlatc.bat <litert_src> <work_dir>
REM
REM  Build a HOST flatc.exe and leave it at <work_dir>\host-tools\bin\flatc.exe.
REM
REM  Console cross-compiles must NOT build the flatbuffers `flatc` TARGET with the
REM  target toolchain -- it would emit a target binary that can't run on the Windows
REM  host to generate schema headers. So we build a host flatc once, natively
REM  (x64 MSVC), and every console build reuses it via TFLITE_HOST_TOOLS_DIR.
REM  Idempotent: skips if the exe already exists.
REM ============================================================================
SET "LITERT_SRC=%~1"
SET "WORK=%~2"
IF "%WORK%"=="" ( ECHO _BuildHostFlatc: usage ^<litert_src^> ^<work_dir^>.>&2 & ENDLOCAL & EXIT /B 2 )

SET "HOST_TOOLS=%WORK%\host-tools"
SET "FLATC=%HOST_TOOLS%\bin\flatc.exe"
IF EXIST "%FLATC%" (
	ECHO   [skip] host flatc already at "%FLATC%"
	ENDLOCAL & EXIT /B 0
)

SET "HOSTBUILD=%WORK%\host-flatc-build"
REM A stale FETCHCONTENT_FULLY_DISCONNECTED=ON left in an existing CMake cache
REM blocks every FetchContent download (cache vars persist); -U it up front.
SET "NETWORK_CONFIGURE_ARG=-UFETCHCONTENT_FULLY_DISCONNECTED"
IF NOT DEFINED VCVARSALL_PATH (
	ECHO   [X] VCVARSALL_PATH not set -- run via BuildAndInstallLiteRT.bat ^(preflight exports it^) or set it. 1>&2
	ENDLOCAL & EXIT /B 1
)
CALL "%VCVARSALL_PATH%" x64 || ( ENDLOCAL & EXIT /B 1 )

REM Configure the tflite tree natively just far enough to build the flatc target.
cmake -G Ninja -S "%LITERT_SRC%\tflite" -B "%HOSTBUILD%" ^
	-DCMAKE_BUILD_TYPE=Release ^
	-DCMAKE_POLICY_VERSION_MINIMUM=3.5 ^
	%NETWORK_CONFIGURE_ARG% ^
	-DTFLITE_ENABLE_XNNPACK=OFF -DTFLITE_ENABLE_GPU=OFF || ( ENDLOCAL & EXIT /B 1 )

cmake --build "%HOSTBUILD%" --target flatc || ( ENDLOCAL & EXIT /B 1 )

REM Locate the produced flatc.exe and stage it. NB: use `dir /b /s` to find the
REM ACTUAL file -- `FOR /R <dir> %%F IN (flatc.exe)` does NOT search; with a
REM non-wildcard name it just joins it onto every subdir and returns the first
REM (nonexistent) path, so the copy would fail.
SET "FOUND="
FOR /F "delims=" %%F IN ('dir /b /s "%HOSTBUILD%\flatc.exe" 2^>NUL') DO IF NOT DEFINED FOUND SET "FOUND=%%F"
IF NOT DEFINED FOUND (
	ECHO   [X] flatc.exe not found after build. 1>&2
	ENDLOCAL & EXIT /B 1
)
IF NOT EXIST "%HOST_TOOLS%\bin" MKDIR "%HOST_TOOLS%\bin" 2>NUL
COPY /Y "%FOUND%" "%FLATC%" >NUL || ( ECHO   [X] failed to copy host flatc: "%FOUND%" -^> "%FLATC%". 1>&2 & ENDLOCAL & EXIT /B 1 )
ECHO   [ok] host flatc -> "%FLATC%"
ENDLOCAL & EXIT /B 0
