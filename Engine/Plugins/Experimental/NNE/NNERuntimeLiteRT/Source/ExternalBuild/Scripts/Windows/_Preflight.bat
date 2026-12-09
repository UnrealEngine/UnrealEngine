@REM Copyright Epic Games, Inc. All Rights Reserved.
@REM Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
@ECHO OFF
REM DisableDelayedExpansion (explicit -- SETLOCAL otherwise inherits): this
REM script uses no !var! and consumes env paths (QAIRT_SDK_ROOT, VCVARSALL_PATH)
REM that must be tested and printed verbatim, '!' included.
SETLOCAL EnableExtensions DisableDelayedExpansion
REM ============================================================================
REM  _Preflight.bat -- validate the host toolchain before any long build runs.
REM
REM  Reads pins from VersionManifest.txt (via _ReadManifest.bat) and checks the
REM  tools each requested target needs. Fails early with a remediation message
REM  instead of dying 20 minutes into a CMake configure.
REM
REM  Expects the _ParseArgs exports already in the environment: BUILD_ANDROID,
REM  BUILD_AOTHOST_QUALCOMM, PLATFORM_LIST, UE5_ROOT, DO_INSTALL, P4_ENABLED,
REM  REQUIRE_P4.
REM ============================================================================
IF NOT DEFINED ARGS_PARSED ( ECHO _Preflight: run via the front door ^(args not parsed^).>&2 & EXIT /B 1 )

CALL "%~dp0_ReadManifest.bat" || EXIT /B 1

SET "FAIL="

ECHO ========================================================
ECHO  Preflight - toolchain validation
ECHO ========================================================

REM Always required.
CALL :need git    "Git"
CALL :need cmake  "CMake min %M_CMake_MinVersion%"
CALL :need ninja  "Ninja"
CALL :need python "Python"
CALL :check_cmake_version

REM vcvarsall -- needed for every Windows-host compile (Win64 + host flatc + any
REM clang-cl console substrate). Exported past ENDLOCAL below so the build
REM phases (_BuildHostFlatc + the BuildForUE bats) use the validated path.
IF NOT DEFINED VCVARSALL_PATH CALL :find_vcvarsall
REM Same policy as QAIRT_SDK_ROOT below: the value feeds BuildLiteRT, which
REM runs under delayed expansion, so a '!' in it would be corrupted there.
SET "BANG_CHECK=x%VCVARSALL_PATH%"
IF NOT "%BANG_CHECK%"=="%BANG_CHECK:!=%" (
	ECHO   [X] VCVARSALL_PATH must not contain '!' ^(the build scripts run under cmd delayed expansion^). 1>&2
	SET "FAIL=1"
) ELSE IF DEFINED VCVARSALL_PATH (
	ECHO   [ok] vcvarsall : "%VCVARSALL_PATH%"
) ELSE (
	ECHO   [X] vcvarsall.bat not found; set VCVARSALL_PATH to your VS vcvarsall.bat. 1>&2
	SET "FAIL=1"
)

REM Android.
IF DEFINED BUILD_ANDROID CALL :check_android

REM AotHostQualcomm. The plain AotHost set needs only the always-required tools.
IF DEFINED BUILD_AOTHOST_QUALCOMM CALL :check_qairt

REM Consoles.
REM The base tree stays platform-agnostic (no NDA names here). Each console
REM extension may ship its own Scripts\Windows\Preflight.bat to validate its SDK;
REM we call it if present, else just note it'll be validated at build time.
FOR %%P IN (%PLATFORM_LIST%) DO CALL :check_console "%%P"

REM Install / P4.
IF DEFINED DO_INSTALL IF DEFINED P4_ENABLED CALL :check_p4

ECHO ========================================================
IF DEFINED FAIL (
	ECHO  Preflight FAILED - fix the [X] items above. 1>&2
	ENDLOCAL & EXIT /B 1
)
ECHO  Preflight OK
ECHO ========================================================
ENDLOCAL & SET "VCVARSALL_PATH=%VCVARSALL_PATH%" & EXIT /B 0


:need
REM :need <exe> <label>  -- verify <exe> resolves on PATH; sets FAIL on miss.
WHERE %~1 >NUL 2>&1
IF ERRORLEVEL 1 (
	ECHO   [X] %~2 not found on PATH ^(%~1^). 1>&2
	SET "FAIL=1"
	GOTO :eof
)
ECHO   [ok] %~2
GOTO :eof

:find_vcvarsall
FOR %%E IN (Enterprise Professional Community BuildTools) DO (
	IF EXIST "C:\Program Files\Microsoft Visual Studio\2022\%%E\VC\Auxiliary\Build\vcvarsall.bat" (
		SET "VCVARSALL_PATH=C:\Program Files\Microsoft Visual Studio\2022\%%E\VC\Auxiliary\Build\vcvarsall.bat"
		GOTO :eof
	)
)
GOTO :eof

:check_cmake_version
REM Enforce the CMake MAJOR-version floor from the manifest -- this is the pin
REM that actually bites (CMake 3.x on PATH fails the CMake-4 dep graph). Major-only
REM keeps the compare cheap + robust; finer pinning is left to the build's own
REM cmake_minimum_required. Skips silently if cmake wasn't found (:need already
REM flagged that) or the version can't be parsed.
SET "CMVER="
FOR /F "tokens=3" %%V IN ('cmake --version 2^>NUL ^| findstr /b /i "cmake version"') DO IF NOT DEFINED CMVER SET "CMVER=%%V"
IF NOT DEFINED CMVER GOTO :eof
FOR /F "tokens=1 delims=." %%A IN ("%CMVER%") DO SET "CMMAJ=%%A"
FOR /F "tokens=1 delims=." %%A IN ("%M_CMake_MinVersion%") DO SET "MINMAJ=%%A"
IF NOT DEFINED CMMAJ GOTO :eof
IF NOT DEFINED MINMAJ GOTO :eof
IF %CMMAJ% LSS %MINMAJ% (
	ECHO   [X] CMake %CMVER% below required major %MINMAJ% ^(manifest min %M_CMake_MinVersion%^). 1>&2
	SET "FAIL=1"
	GOTO :eof
)
ECHO   [ok] CMake version %CMVER%
GOTO :eof

:check_android
IF DEFINED ANDROID_NDK_ROOT (
	ECHO   [ok] Android NDK : "%ANDROID_NDK_ROOT%"
	GOTO :eof
)
IF EXIST "%LOCALAPPDATA%\Android\Sdk\ndk\" (
	ECHO   [ok] Android NDK : auto-pick newest under %%LOCALAPPDATA%%\Android\Sdk\ndk
	GOTO :eof
)
ECHO   [X] Android requested but ANDROID_NDK_ROOT unset and no SDK NDK found. 1>&2
ECHO       Floor: NDK %M_Android_NdkVersionFloor%. 1>&2
SET "FAIL=1"
GOTO :eof

:check_qairt
REM The Qualcomm AI Runtime (QAIRT) SDK supplies the QNN headers the NPU compile
REM links against and the 3 host DLLs the vendor plugin dlopens. Root comes from
REM the environment -- never a hardcoded machine path; version pinned in the
REM manifest (Qairt.Version). Fail closed on any missing piece.
IF NOT DEFINED M_Qairt_Version (
	ECHO   [X] VersionManifest.txt Qairt.Version is missing or empty. 1>&2
	SET "FAIL=1"
	GOTO :eof
)
IF NOT DEFINED QAIRT_SDK_ROOT (
	ECHO   [X] AotHostQualcomm requested but QAIRT_SDK_ROOT is unset. 1>&2
	ECHO       Point it at the QAIRT SDK root ^(manifest pin: %M_Qairt_Version%^). 1>&2
	SET "FAIL=1"
	GOTO :eof
)
REM The value feeds BuildLiteRT, which runs under delayed expansion; a '!' in
REM it would be corrupted there. Fail closed here (same policy as _ParseArgs).
SET "BANG_CHECK=x%QAIRT_SDK_ROOT%"
IF NOT "%BANG_CHECK%"=="%BANG_CHECK:!=%" (
	ECHO   [X] QAIRT_SDK_ROOT must not contain '!' ^(the build scripts run under cmd delayed expansion^). 1>&2
	SET "FAIL=1"
	GOTO :eof
)
IF NOT EXIST "%QAIRT_SDK_ROOT%\include\QNN\QnnLog.h" (
	ECHO   [X] QAIRT_SDK_ROOT lacks include\QNN\QnnLog.h: "%QAIRT_SDK_ROOT%". 1>&2
	SET "FAIL=1"
	GOTO :eof
)
SET "QAIRT_MISSING_DLL="
FOR %%D IN (QnnHtp.dll HtpPrepare.dll QnnSystem.dll) DO (
	IF NOT EXIST "%QAIRT_SDK_ROOT%\lib\x86_64-windows-msvc\%%D" SET "QAIRT_MISSING_DLL=%%D"
)
IF DEFINED QAIRT_MISSING_DLL (
	ECHO   [X] QAIRT host DLL missing: lib\x86_64-windows-msvc\%QAIRT_MISSING_DLL% under "%QAIRT_SDK_ROOT%". 1>&2
	SET "FAIL=1"
	GOTO :eof
)
REM Soft version reconciliation: warn when the pinned version string appears
REM nowhere in the SDK root path (the community SDK installs into a versioned
REM dir). The SHA pins in the manifest are the hard check (VerifyArtifacts).
ECHO "%QAIRT_SDK_ROOT%" | FINDSTR /C:"%M_Qairt_Version%" >NUL || (
	ECHO   [warn] QAIRT_SDK_ROOT path does not mention manifest Qairt.Version=%M_Qairt_Version%; DLL SHA pins will decide.
)
ECHO   [ok] QAIRT SDK : "%QAIRT_SDK_ROOT%"
GOTO :eof

:check_console
REM Delegate to the extension's own Preflight.bat (lives in the NDA tree) so the
REM base holds no platform-specific SDK rules or NDA names.
SET "P=%~1"
SET "EXT_PRE=%UE5_ROOT%\Engine\Platforms\%P%\Plugins\Experimental\NNE\NNERuntimeLiteRT\Source\ExternalBuild\Scripts\Windows\Preflight.bat"
IF EXIST "%EXT_PRE%" (
	CALL "%EXT_PRE%"
	IF ERRORLEVEL 1 SET "FAIL=1"
	GOTO :eof
)
ECHO   [..] %P% : no extension preflight; validated at build time.
GOTO :eof

:check_p4
WHERE p4 >NUL 2>&1
IF ERRORLEVEL 1 (
	IF DEFINED REQUIRE_P4 (
		ECHO   [X] -require-p4 set but p4.exe not in PATH. 1>&2
		SET "FAIL=1"
		GOTO :eof
	)
	ECHO   [warn] p4 not found; install will stage only ^(no changelist^).
	GOTO :eof
)
ECHO   [ok] p4 : present
GOTO :eof
