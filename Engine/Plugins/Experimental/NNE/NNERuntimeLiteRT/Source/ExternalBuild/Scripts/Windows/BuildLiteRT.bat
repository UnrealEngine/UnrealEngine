@REM Copyright Epic Games, Inc. All Rights Reserved.
@ECHO OFF
SETLOCAL EnableExtensions EnableDelayedExpansion
REM ============================================================================
REM  BuildLiteRT.bat -- build the LiteRT runtime + consumer-link libs for every
REM  requested target. LiteRT's shape: prebuilt runtime DLL/.so on Win64/Android
REM  (LiteRT interprets .tflite -- no host compiler, no cook-time cross-compile),
REM  from-source CPU static archive on consoles.
REM
REM  Phases (each gated by the _ParseArgs exports):
REM    0. Clone + validate + patch the LiteRT source (shared by console builds).
REM    1. Win64  : download prebuilt libLiteRt.dll, gen import lib, build the
REM                NNELiteRTAbseil + NNELiteRTCxx consumer libs.
REM    2. Android: same three modules' Android bats + prebuilt .so download.
REM    3. Console: host flatc once, then each extension's BuildWindows.bat with an
REM                ISOLATED per-platform build dir + an artifact-manifest path.
REM
REM  Run via the front door (BuildAndInstallLiteRT.bat); it parses args first.
REM ============================================================================
IF NOT DEFINED ARGS_PARSED ( CALL "%~dp0_ParseArgs.bat" %* || EXIT /B 1 )
CALL "%~dp0_ReadManifest.bat" || EXIT /B 1

REM Canonicalized anchors.
FOR %%I IN ("%~dp0..\..")          DO SET "EXTBUILD_DIR=%%~fI"
FOR %%I IN ("%~dp0..\..\..\..")    DO SET "PLUGIN_ROOT=%%~fI"
SET "THIRDPARTY=%PLUGIN_ROOT%\Source\ThirdParty"
SET "PATCH_DIR=%EXTBUILD_DIR%\Patch"
SET "LITERT_SRC=%WORKING_DIR%\litert-org"
SET "DL_CACHE=%WORKING_DIR%\download-cache"
SET "ARTIFACTS=%WORKING_DIR%\Artifacts"

REM Manifest-derived ThirdParty version dirs (abseil's own; Cxx tracks the
REM LiteRT release = GitTag minus the leading 'v').
SET "ABSL_VERSION=%M_Abseil_Version%"
SET "CXX_VERSION=%M_LiteRT_GitTag%"
IF /I "%CXX_VERSION:~0,1%"=="v" SET "CXX_VERSION=%CXX_VERSION:~1%"

REM The Build.cs files are the one place a version bump still edits by hand
REM (abseil: Version field + Libs[]; Cxx: lib paths). Catch drift up front
REM instead of at consumer link time.
FINDSTR /C:"%ABSL_VERSION%" "%THIRDPARTY%\NNELiteRTAbseil\NNELiteRTAbseil.Build.cs" >NUL || (
	ECHO   [X] NNELiteRTAbseil.Build.cs does not reference manifest Abseil.Version=%ABSL_VERSION%. 1>&2
	ECHO       Update its Version field ^(+ Libs[] against the produced lib set^). 1>&2
	EXIT /B 1
)
FINDSTR /C:"%CXX_VERSION%" "%THIRDPARTY%\NNELiteRTCxx\NNELiteRTCxx.Build.cs" >NUL || (
	ECHO   [X] NNELiteRTCxx.Build.cs does not reference version dir "%CXX_VERSION%" ^(manifest LiteRT.GitTag^). 1>&2
	ECHO       Update its PublicAdditionalLibraries paths. 1>&2
	EXIT /B 1
)

REM Vendored-source drift: the committed litert/ trees must still match the pinned
REM litert_cc_sdk.zip (+ VendoredHeaders patches). Offline once the zip is synced.
CALL "%~dp0VendorCcSdk.bat" -verify || EXIT /B 1

IF NOT EXIST "%WORKING_DIR%" MKDIR "%WORKING_DIR%" 2>NUL

ECHO.
ECHO #### LiteRT build -- plugin "%PLUGIN_ROOT%"

REM Phase 0 -- clone + validate + patch (needed whenever any from-source console
REM build runs; harmless to skip when only Win64/Android prebuilts are requested).
IF DEFINED PLATFORM_LIST (
	IF DEFINED DRY_RUN (
		ECHO   [dry-run] would clone/validate/patch the LiteRT source at "%LITERT_SRC%".
	) ELSE (
		CALL :prepare_source || GOTO :fail
	)
)

REM Phase 1 -- Win64
IF DEFINED BUILD_WIN64 (
	ECHO.
	ECHO ========= Win64 =========
	IF DEFINED CLEAN CALL :clean Win64
	IF DEFINED DRY_RUN (
		ECHO   [dry-run] would build Win64: download libLiteRt.dll, import lib, abseil + NNELiteRTCxx, then verify.
	) ELSE (
		CALL :win64 || GOTO :fail
		CALL "%~dp0VerifyArtifacts.bat" Win64 || GOTO :fail
	)
)

REM Phase 2 -- Android
IF DEFINED BUILD_ANDROID (
	ECHO.
	ECHO ========= Android =========
	IF DEFINED CLEAN CALL :clean Android
	IF DEFINED DRY_RUN (
		ECHO   [dry-run] would build Android: download libLiteRt.so, abseil + NNELiteRTCxx ^(arm64^), then verify.
	) ELSE (
		CALL :android || GOTO :fail
		CALL "%~dp0VerifyArtifacts.bat" Android || GOTO :fail
	)
)

REM Phase 3 -- consoles
IF DEFINED PLATFORM_LIST (
	IF DEFINED DRY_RUN (
		FOR %%P IN (%PLATFORM_LIST%) DO ECHO   [dry-run] would build console %%P from source ^(host flatc + extension BuildWindows.bat^).
	) ELSE (
		REM Host flatc once; every console cross-build reuses it.
		CALL "%~dp0_BuildHostFlatc.bat" "%LITERT_SRC%" "%WORKING_DIR%" || GOTO :fail
		SET "HOST_TOOLS_DIR=%WORKING_DIR%\host-tools"
		FOR %%P IN (%PLATFORM_LIST%) DO (
			ECHO.
			ECHO ========= Console: %%P =========
			CALL :console "%%P" || GOTO :fail
		)
	)
)

ECHO.
ECHO #### LiteRT build: DONE
ENDLOCAL & EXIT /B 0


REM ===========================================================================
REM Phase 0 helper
REM ===========================================================================
:prepare_source
ECHO.
ECHO ========= LiteRT source ^(%M_LiteRT_GitTag% @ %M_LiteRT_GitCommitSha%^) =========
IF NOT EXIST "%LITERT_SRC%\.git" (
	IF DEFINED OFFLINE ( ECHO   [X] -offline but no clone at "%LITERT_SRC%". 1>&2 & EXIT /B 1 )
	ECHO   [clone] %M_LiteRT_GitRepository%
	git clone -n "%M_LiteRT_GitRepository%" "%LITERT_SRC%" || EXIT /B 1
)
PUSHD "%LITERT_SRC%" || EXIT /B 1
REM -allow-dirty-source: the dev is managing this tree themselves (local LiteRT
REM edits / pre-applied patches). Use it as-is -- skip checkout/reset/clean AND
REM patch application -- and return. Without the flag we hard-reset for a
REM reproducible build, but ANNOUNCE it first so the destructive step is never
REM silent (the default scratch tree lives under Intermediate/, but a -dir
REM override could point at a real checkout).
IF DEFINED ALLOW_DIRTY (
	ECHO   [allow-dirty] using the tree as-is; skipping checkout/reset/clean + patch apply.
	POPD
	EXIT /B 0
)
ECHO   [reset] hard-reset + clean to %M_LiteRT_GitTag% ^(discards local changes here; pass -allow-dirty-source to keep them^).
IF NOT DEFINED OFFLINE git fetch --tags --quiet
REM Pin to the manifest tag, hard-reset + clean so leftover per-platform patches
REM from a prior run never contaminate this one.
git -c advice.detachedHead=false checkout --quiet "%M_LiteRT_GitTag%" || ( POPD & EXIT /B 1 )
git reset --hard --quiet HEAD || ( POPD & EXIT /B 1 )
git clean -xfd --quiet || ( POPD & EXIT /B 1 )
REM Verify resolved commit unless TODO_FILL (first-run discovery).
FOR /F "delims=" %%S IN ('git rev-parse --short HEAD') DO SET "HEADSHA=%%S"
IF /I "%M_LiteRT_GitCommitSha%"=="TODO_FILL" (
	ECHO   [note] resolved commit %HEADSHA% -- paste into VersionManifest.txt LiteRT.GitCommitSha
) ELSE (
	ECHO %M_LiteRT_GitCommitSha% | findstr /b /i "%HEADSHA%" >NUL || git rev-parse HEAD | findstr /b /i "%M_LiteRT_GitCommitSha%" >NUL || (
		ECHO   [X] cloned HEAD %HEADSHA% != manifest LiteRT.GitCommitSha %M_LiteRT_GitCommitSha%. 1>&2
		POPD & EXIT /B 1
	)
	ECHO   [ok] commit %HEADSHA% matches manifest
)
REM Apply the in-source CMake patches in order.
FOR %%G IN ("%PATCH_DIR%\0*.patch") DO (
	ECHO   [patch] %%~nxG
	git apply "%%G" || ( ECHO   [X] failed to apply %%~nxG 1>&2 & POPD & EXIT /B 1 )
)
POPD
EXIT /B 0


REM ===========================================================================
REM Phase 1 -- Win64 (prebuilt DLL + import lib + consumer libs)
REM ===========================================================================
:win64
SET "BIN_WIN64=%PLUGIN_ROOT%\Binaries\ThirdParty\NNELiteRT\Win64"
IF NOT EXIST "%BIN_WIN64%" MKDIR "%BIN_WIN64%" 2>NUL

ECHO   [1/3] prebuilt libLiteRt.dll
CALL "%~dp0_Download.bat" "%M_LiteRT_Win64Dll_Url%" "%BIN_WIN64%\libLiteRt.dll" "%M_LiteRT_Win64Dll_Sha256%" "%DL_CACHE%" || EXIT /B 1

ECHO   [2/3] import lib ^(NNELiteRT/BuildForUE^)
CALL "%THIRDPARTY%\NNELiteRT\BuildForUE\Windows\BuildForWindows.bat" || EXIT /B 1

ECHO   [3/3] consumer libs ^(abseil + NNELiteRTCxx^)
CALL :absl_win64 || EXIT /B 1
CALL :cxx_win64 || EXIT /B 1

REM The build wrote everything into its final tree homes already (download ->
REM Binaries, BuildForUE -> Source/ThirdParty/.../lib). Record those dirs so the
REM installer reconciles exactly them.
CALL :manifest_begin Win64
CALL :manifest_dir "%PLUGIN_ROOT%\Binaries\ThirdParty\NNELiteRT\Win64"
CALL :manifest_dir "%THIRDPARTY%\NNELiteRT\lib\Win64"
CALL :manifest_dir "%THIRDPARTY%\NNELiteRTAbseil\%ABSL_VERSION%\lib\Win64"
CALL :manifest_dir "%THIRDPARTY%\NNELiteRTCxx\%CXX_VERSION%\lib\Win64"
EXIT /B 0

:absl_win64
SET "BAT=%THIRDPARTY%\NNELiteRTAbseil\BuildForUE\Windows\BuildForWindows.bat"
IF NOT EXIST "%BAT%" ( ECHO   [X] missing "%BAT%". 1>&2 & EXIT /B 1 )
CALL "%BAT%" || EXIT /B 1
EXIT /B 0

:cxx_win64
SET "BAT=%THIRDPARTY%\NNELiteRTCxx\BuildForUE\Windows\BuildForWindows.bat"
IF NOT EXIST "%BAT%" ( ECHO   [X] missing "%BAT%". 1>&2 & EXIT /B 1 )
CALL "%BAT%" || EXIT /B 1
EXIT /B 0


REM ===========================================================================
REM Phase 2 -- Android (prebuilt .so + consumer libs)
REM ===========================================================================
:android
REM arm64-v8a is the Android ABI dir name UE's $S(Architecture) uses; both
REM NNELiteRT.Build.cs (Android branch) and NNERuntimeLiteRT_UPL.xml consume the
REM .so from Android\arm64-v8a\, so it MUST land there (not a bare "arm64").
SET "BIN_ANDROID=%PLUGIN_ROOT%\Binaries\ThirdParty\NNELiteRT\Android\arm64-v8a"
IF NOT EXIST "%BIN_ANDROID%" MKDIR "%BIN_ANDROID%" 2>NUL

ECHO   [1/2] prebuilt libLiteRt.so
CALL "%~dp0_Download.bat" "%M_LiteRT_AndroidSo_Url%" "%BIN_ANDROID%\libLiteRt.so" "%M_LiteRT_AndroidSo_Sha256%" "%DL_CACHE%" || EXIT /B 1

ECHO   [2/2] consumer libs ^(abseil + NNELiteRTCxx, arm64^)
SET "ABSL_BAT=%THIRDPARTY%\NNELiteRTAbseil\BuildForUE\Android\BuildForAndroid.bat"
IF NOT EXIST "%ABSL_BAT%" ( ECHO   [X] missing "%ABSL_BAT%". 1>&2 & EXIT /B 1 )
CALL "%ABSL_BAT%" || EXIT /B 1
SET "CXX_BAT=%THIRDPARTY%\NNELiteRTCxx\BuildForUE\Android\BuildForAndroid.bat"
IF NOT EXIST "%CXX_BAT%" ( ECHO   [X] missing "%CXX_BAT%". 1>&2 & EXIT /B 1 )
CALL "%CXX_BAT%" || EXIT /B 1

CALL :manifest_begin Android
CALL :manifest_dir "%PLUGIN_ROOT%\Binaries\ThirdParty\NNELiteRT\Android"
CALL :manifest_dir "%THIRDPARTY%\NNELiteRTAbseil\%ABSL_VERSION%\lib\Android"
CALL :manifest_dir "%THIRDPARTY%\NNELiteRTCxx\%CXX_VERSION%\lib\Android"
EXIT /B 0


REM ===========================================================================
REM Phase 3 -- one console
REM ===========================================================================
:console
SET "P=%~1"
SET "EXT_ROOT=%UE5_ROOT%\Engine\Platforms\%P%\Plugins\Experimental\NNE\NNERuntimeLiteRT"
SET "EXT_BUILD=%EXT_ROOT%\Source\ExternalBuild\Scripts\Windows\BuildWindows.bat"
IF NOT EXIST "%EXT_BUILD%" ( ECHO   [skip] %P% has no BuildWindows.bat. & EXIT /B 0 )

REM Isolated per-platform build dir -- never a shared _deps, so one platform's
REM source patches can't contaminate another's fetched dependency checkout.
SET "PLAT_BUILD=%WORKING_DIR%\console-%P%"
SET "PLAT_MANIFEST=%ARTIFACTS%\%P%\artifact_manifest.txt"
IF NOT EXIST "%ARTIFACTS%\%P%" MKDIR "%ARTIFACTS%\%P%" 2>NUL

REM Contract: BuildWindows.bat <litert_src> <build_dir> <host_tools_dir> <manifest_out>
CALL "%EXT_BUILD%" "%LITERT_SRC%" "%PLAT_BUILD%" "%HOST_TOOLS_DIR%" "%PLAT_MANIFEST%" || EXIT /B 1
EXIT /B 0


REM ===========================================================================
REM Artifact manifest for the Win64/Android prebuilt phases. The installer
REM consumes these (and the console-written ones) so it holds no platform paths.
REM Console phases write their own manifests (their lib sets differ).
REM
REM Manifest line grammar (also honored from console manifests):
REM   Platform=<name>
REM   ReconcileDir=<absolute dir>     p4 reconcile target (build wrote here in place)
REM   Copy=<src>|<dst>                installer robocopies src->dst before reconcile
REM   BuildInfo=<absolute file>       a build-written stamp file to reconcile
REM                                   (console from-source manifests only; the
REM                                   prebuilt platforms' provenance IS the
REM                                   VersionManifest URL+SHA pins)
REM ===========================================================================
:manifest_begin
SET "CURMANIFEST=%ARTIFACTS%\%~1\artifact_manifest.txt"
IF NOT EXIST "%ARTIFACTS%\%~1" MKDIR "%ARTIFACTS%\%~1" 2>NUL
> "%CURMANIFEST%" ECHO Platform=%~1
EXIT /B 0

:manifest_dir
IF EXIST "%~1" >>"%CURMANIFEST%" ECHO ReconcileDir=%~f1
EXIT /B 0


REM ===========================================================================
REM -clean -- wipe a platform's deliverable homes so the build must regenerate
REM them from scratch (the post-phase VerifyArtifacts then proves it did). These
REM are the same homes VerifyArtifacts asserts. -dry-run previews without deleting.
REM ===========================================================================
:clean
SET "CP=%~1"
ECHO   [clean] %CP%: wiping deliverable homes ^(forces a from-scratch rebuild^)
IF /I "%CP%"=="Win64" (
	CALL :wipe "%THIRDPARTY%\NNELiteRTAbseil\%ABSL_VERSION%\lib\Win64"
	CALL :wipe "%THIRDPARTY%\NNELiteRTCxx\%CXX_VERSION%\lib\Win64"
	CALL :wipe "%THIRDPARTY%\NNELiteRT\lib\Win64"
	CALL :wipe "%PLUGIN_ROOT%\Binaries\ThirdParty\NNELiteRT\Win64\libLiteRt.dll"
) ELSE (
	CALL :wipe "%THIRDPARTY%\NNELiteRTAbseil\%ABSL_VERSION%\lib\Android"
	CALL :wipe "%THIRDPARTY%\NNELiteRTCxx\%CXX_VERSION%\lib\Android"
	CALL :wipe "%PLUGIN_ROOT%\Binaries\ThirdParty\NNELiteRT\Android\arm64-v8a\libLiteRt.so"
)
EXIT /B 0

:wipe
IF NOT EXIST "%~1" EXIT /B 0
IF DEFINED DRY_RUN ( ECHO        [dry-run] would wipe %~1 & EXIT /B 0 )
ECHO        - %~1
IF EXIST "%~1\" ( attrib -R "%~1\*" /S >NUL 2>&1 & rmdir /s /q "%~1" 2>NUL ) ELSE ( attrib -R "%~1" >NUL 2>&1 & del /f /q "%~1" 2>NUL )
EXIT /B 0


:fail
ECHO. 1>&2
ECHO #### LiteRT build FAILED. 1>&2
ENDLOCAL & EXIT /B 1
