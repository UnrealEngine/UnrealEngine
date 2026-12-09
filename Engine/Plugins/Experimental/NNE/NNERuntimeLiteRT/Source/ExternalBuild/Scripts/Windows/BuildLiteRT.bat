@REM Copyright Epic Games, Inc. All Rights Reserved.
@REM Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
@ECHO OFF
SETLOCAL EnableExtensions EnableDelayedExpansion
REM ============================================================================
REM  BuildLiteRT.bat -- build the LiteRT runtime + consumer-link libs for every
REM  requested target. LiteRT's shape: prebuilt runtime DLL/.so on Win64/Android
REM  (LiteRT interprets .tflite -- no host compiler, no cook-time cross-compile),
REM  from-source CPU static archive on consoles.
REM
REM  Phases (each gated by the _ParseArgs exports):
REM    0. Clone + validate + patch the LiteRT source (shared by the from-source
REM       builds: consoles + AotHost*; AotHost* adds Patch\Aot\ + wrapper sources).
REM    1. Win64  : download prebuilt libLiteRt.dll, gen import lib, build the
REM                NNELiteRTAbseil + NNELiteRTCxx consumer libs.
REM    2. Android: same three modules' Android bats + prebuilt .so download.
REM    3. AotHost: LiteRT half of the cook box -- LiteRtAot.dll + LiteRt.dll,
REM                from-source (NPU CMake) in an ISOLATED build dir; no vendor SDK.
REM    3b. AotHostQualcomm: Qualcomm half -- the vendor compiler plugin (built)
REM                + 3 QAIRT host DLLs; needs the QAIRT SDK (env QAIRT_SDK_ROOT,
REM                pins in the manifest).
REM    4. Console: host flatc once, then each extension's BuildWindows.bat with an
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

REM AotHost deliverable homes. Default = the plugin's in-tree Binaries homes:
REM LiteRT-origin cook DLLs in their own NNELiteRTAotHost home (kept apart
REM from the GCS-prebuilt runtime libLiteRt.dll under NNELiteRT), the Qualcomm
REM host set beside its Android siblings. -aot-stage-dir <dir> switches to a
REM flat single-dir dev stage -- inspection/standalone tooling only; the UE
REM consumer resolves the in-tree homes exclusively, no env override.
REM Submission of the staged binaries is TPS-gated (user/Legal-owned).
SET "AOT_HOME_LITERT=%PLUGIN_ROOT%\Binaries\ThirdParty\NNELiteRTAotHost\Win64"
SET "AOT_HOME_VENDOR=%PLUGIN_ROOT%\Binaries\ThirdParty\NNELiteRTNpuQualcomm\Win64"
REM The C-ABI header consumers compile against (the NNELiteRTAotHost module's
REM include dir). Staged with the in-tree DLLs so the committed header cannot
REM drift from the committed LiteRtAot.dll; the flat dev stage (runtime DLLs
REM only) never writes it.
SET "AOT_HEADER_HOME=%THIRDPARTY%\NNELiteRTAotHost\Internal"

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

REM Phase 0 -- clone + validate + patch (needed whenever any from-source build
REM runs: consoles or AotHost*; harmless to skip when only Win64/Android prebuilts
REM are requested).
SET "AOT_ANY="
IF DEFINED BUILD_AOTHOST SET "AOT_ANY=1"
IF DEFINED BUILD_AOTHOST_QUALCOMM SET "AOT_ANY=1"
SET "NEED_SOURCE="
IF DEFINED PLATFORM_LIST SET "NEED_SOURCE=1"
IF DEFINED AOT_ANY SET "NEED_SOURCE=1"
IF DEFINED NEED_SOURCE (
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

REM Phase 3 -- AotHost (LiteRT half of the cook box, from-source, no vendor SDK)
IF DEFINED BUILD_AOTHOST (
	ECHO.
	ECHO ========= AotHost =========
	IF DEFINED CLEAN CALL :clean AotHost
	IF DEFINED DRY_RUN (
		IF DEFINED AOT_STAGE_DIR ( ECHO   [dry-run] would build LiteRtAot.dll + LiteRt.dll into "%WORKING_DIR%\aot-host" and stage FLAT to "%AOT_STAGE_DIR%". ) ELSE ( ECHO   [dry-run] would build LiteRtAot.dll + LiteRt.dll into "%WORKING_DIR%\aot-host" and stage in-tree to "%AOT_HOME_LITERT%" + LiteRtAot.h to "%AOT_HEADER_HOME%". )
	) ELSE (
		CALL :aot_host || GOTO :fail
		IF DEFINED AOT_STAGE_DIR (
			CALL "%~dp0VerifyArtifacts.bat" AotHost -stage-dir "%AOT_STAGE_DIR%" || GOTO :fail
		) ELSE (
			CALL "%~dp0VerifyArtifacts.bat" AotHost || GOTO :fail
		)
	)
)

REM Phase 3b -- AotHostQualcomm (Qualcomm half of the cook box; QAIRT-gated)
IF DEFINED BUILD_AOTHOST_QUALCOMM (
	ECHO.
	ECHO ========= AotHostQualcomm =========
	IF DEFINED CLEAN CALL :clean AotHostQualcomm
	IF DEFINED DRY_RUN (
		IF DEFINED AOT_STAGE_DIR ( ECHO   [dry-run] would build the Qualcomm compiler plugin into "%WORKING_DIR%\aot-host" and stage it + the QAIRT host DLLs FLAT to "%AOT_STAGE_DIR%". ) ELSE ( ECHO   [dry-run] would build the Qualcomm compiler plugin into "%WORKING_DIR%\aot-host" and stage it + the QAIRT host DLLs in-tree to "%AOT_HOME_VENDOR%". )
	) ELSE (
		CALL :aot_host_qualcomm || GOTO :fail
		IF DEFINED AOT_STAGE_DIR (
			CALL "%~dp0VerifyArtifacts.bat" AotHostQualcomm -stage-dir "%AOT_STAGE_DIR%" || GOTO :fail
		) ELSE (
			CALL "%~dp0VerifyArtifacts.bat" AotHostQualcomm || GOTO :fail
		)
	)
)

REM Phase 4 -- consoles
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
git fetch --tags --quiet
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
REM AotHost extras, only when requested this run: the Aot patch set + the
REM versioned wrapper sources copied to where its CMake target expects them.
REM File-disjoint from the base 0*.patch set and CMake-gated on
REM LITERT_ENABLE_NPU, so the shared clone stays valid for any console build
REM in the same invocation.
IF DEFINED AOT_ANY (
	FOR %%G IN ("%PATCH_DIR%\Aot\*.patch") DO (
		ECHO   [patch] Aot\%%~nxG
		git apply "%%G" || ( ECHO   [X] failed to apply Aot\%%~nxG 1>&2 & POPD & EXIT /B 1 )
	)
	ECHO   [copy] AotCApi wrapper sources -^> litert\tools\aot_c_api\
	IF NOT EXIST "litert\tools\aot_c_api" MKDIR "litert\tools\aot_c_api"
	COPY /Y "%EXTBUILD_DIR%\AotCApi\LiteRtAot.h" "litert\tools\aot_c_api\" >NUL || ( ECHO   [X] copy LiteRtAot.h failed 1>&2 & POPD & EXIT /B 1 )
	COPY /Y "%EXTBUILD_DIR%\AotCApi\aot_c_api.cc" "litert\tools\aot_c_api\" >NUL || ( ECHO   [X] copy aot_c_api.cc failed 1>&2 & POPD & EXIT /B 1 )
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
REM Phase 4 -- one console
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
REM Phases 3/3b -- the AotHost cook box, from source, in two independent halves:
REM   AotHost          LiteRtAot.dll + LiteRt.dll (LiteRT source only, no SDK)
REM   AotHostQualcomm  LiteRtCompilerPlugin_Qualcomm.dll (built) + QnnHtp.dll,
REM                    HtpPrepare.dll, QnnSystem.dll (QAIRT SDK host libs the
REM                    plugin dlopens) -- the only half that needs QAIRT_SDK_ROOT
REM
REM Both halves share one NPU-on CMake configure into an ISOLATED build dir
REM (%WORKING_DIR%\aot-host): its _deps checkout must never touch the console
REM builds' (same reason the consoles isolate per-platform).
REM The UE consumer (NNERuntimeLiteRTAotCompiler.cpp) resolves exactly these
REM homes: the two in-tree Binaries dirs (AOT_HOME_LITERT/_VENDOR). It has no
REM env override -- a flat -aot-stage-dir stage is not consumed by UE.
REM ===========================================================================
:aot_host
REM LiteRT half: LiteRtAot.dll + LiteRt.dll (the vendor plugin's cook-time
REM import; LiteRtAot itself links LiteRT statically), built from LiteRT
REM source alone -- no vendor SDK involved. Both targets explicitly: nothing
REM in LiteRtAot's dependency graph builds the shared LiteRt.dll.
CALL :aot_build_target "LiteRtAot litert_runtime_c_api_shared_lib" || EXIT /B 1
ECHO   [3/3] stage the LiteRT cook DLLs
SET "AOT_BUILD=%WORKING_DIR%\aot-host"
IF DEFINED AOT_STAGE_DIR (
	REM Flat dev stage (-aot-stage-dir): both halves share one dir, nothing
	REM recorded for P4; not consumed by UE (the consumer reads the in-tree homes).
	CALL :aot_stage_one "%AOT_BUILD%\tools\LiteRtAot.dll" "%AOT_STAGE_DIR%" || EXIT /B 1
	CALL :aot_stage_one "%AOT_BUILD%\c\LiteRt.dll" "%AOT_STAGE_DIR%" || EXIT /B 1
	CALL :manifest_begin AotHost
	REM !vars! not %%: CURMANIFEST is set by the CALL above only AFTER this block's
	REM parse-time expansion, and ( ) & in the unquoted stage path must not become
	REM live block syntax (delayed expansion happens after parsing).
	>>"!CURMANIFEST!" ECHO # StageDir=!AOT_STAGE_DIR! -- flat dev stage, not reconciled
	ECHO   [ok] AotHost staged flat -- dev artifact only; the UE consumer reads the in-tree homes.
	EXIT /B 0
)
REM In-tree: the manifest records EXACT FILES (ReconcileFile= -- add/edit only):
REM a directory reconcile next to submitted binaries could open deletes in an
REM incomplete workspace.
CALL :aot_stage_one "%AOT_BUILD%\tools\LiteRtAot.dll" "%AOT_HOME_LITERT%" || EXIT /B 1
CALL :aot_stage_one "%AOT_BUILD%\c\LiteRt.dll" "%AOT_HOME_LITERT%" || EXIT /B 1
CALL :aot_stage_one "%EXTBUILD_DIR%\AotCApi\LiteRtAot.h" "%AOT_HEADER_HOME%" || EXIT /B 1
CALL :manifest_begin AotHost
FOR %%F IN (LiteRtAot.dll LiteRt.dll) DO >>"%CURMANIFEST%" ECHO ReconcileFile=%AOT_HOME_LITERT%\%%F
>>"%CURMANIFEST%" ECHO ReconcileFile=%AOT_HEADER_HOME%\LiteRtAot.h
ECHO   [ok] AotHost staged in-tree.
EXIT /B 0

:aot_host_qualcomm
REM Qualcomm half: the vendor compiler plugin (built from LiteRT's Apache
REM vendors/qualcomm source against QNN headers) + the 3 QAIRT SDK host DLLs it
REM dlopens. The only stage that touches the QAIRT SDK.
IF NOT DEFINED QAIRT_SDK_ROOT ( ECHO   [X] QAIRT_SDK_ROOT unset -- run via the front door so preflight gates it. 1>&2 & EXIT /B 1 )
CALL :aot_build_target qnn_compiler_plugin || EXIT /B 1
ECHO   [3/3] stage the Qualcomm cook DLLs
SET "AOT_BUILD=%WORKING_DIR%\aot-host"
IF DEFINED AOT_STAGE_DIR (
	CALL :aot_stage_one "%AOT_BUILD%\vendors\qualcomm\compiler\LiteRtCompilerPlugin_Qualcomm.dll" "%AOT_STAGE_DIR%" || EXIT /B 1
	REM The plugin imports LiteRt.dll (built as its link dependency): a
	REM Qualcomm-only flat stage must be loadable without the AotHost token.
	CALL :aot_stage_one "%AOT_BUILD%\c\LiteRt.dll" "%AOT_STAGE_DIR%" || EXIT /B 1
	CALL :aot_stage_one "%QAIRT_SDK_ROOT%\lib\x86_64-windows-msvc\QnnHtp.dll" "%AOT_STAGE_DIR%" || EXIT /B 1
	CALL :aot_stage_one "%QAIRT_SDK_ROOT%\lib\x86_64-windows-msvc\HtpPrepare.dll" "%AOT_STAGE_DIR%" || EXIT /B 1
	CALL :aot_stage_one "%QAIRT_SDK_ROOT%\lib\x86_64-windows-msvc\QnnSystem.dll" "%AOT_STAGE_DIR%" || EXIT /B 1
	CALL :manifest_begin AotHostQualcomm
	REM !vars! not %%: CURMANIFEST is set by the CALL above only AFTER this block's
	REM parse-time expansion, and ( ) & in the unquoted stage path must not become
	REM live block syntax (delayed expansion happens after parsing).
	>>"!CURMANIFEST!" ECHO # StageDir=!AOT_STAGE_DIR! -- flat dev stage, not reconciled
	ECHO   [ok] AotHostQualcomm staged flat -- dev artifact only; the UE consumer reads the in-tree homes.
	EXIT /B 0
)
REM In-tree: the vendor dlopen set beside its Android siblings; exact files only
REM (see :aot_host). Submission of the staged set is TPS-gated. Deliberately NO
REM LiteRt.dll copy here: the in-tree consumer preloads it from the AotHost home
REM before any plugin loads (LiteRtAot.h plugin-directory contract), so only the
REM single-dir flat stage must co-locate it.
CALL :aot_stage_one "%AOT_BUILD%\vendors\qualcomm\compiler\LiteRtCompilerPlugin_Qualcomm.dll" "%AOT_HOME_VENDOR%" || EXIT /B 1
CALL :aot_stage_one "%QAIRT_SDK_ROOT%\lib\x86_64-windows-msvc\QnnHtp.dll" "%AOT_HOME_VENDOR%" || EXIT /B 1
CALL :aot_stage_one "%QAIRT_SDK_ROOT%\lib\x86_64-windows-msvc\HtpPrepare.dll" "%AOT_HOME_VENDOR%" || EXIT /B 1
CALL :aot_stage_one "%QAIRT_SDK_ROOT%\lib\x86_64-windows-msvc\QnnSystem.dll" "%AOT_HOME_VENDOR%" || EXIT /B 1
CALL :manifest_begin AotHostQualcomm
FOR %%F IN (LiteRtCompilerPlugin_Qualcomm.dll QnnHtp.dll HtpPrepare.dll QnnSystem.dll) DO >>"%CURMANIFEST%" ECHO ReconcileFile=%AOT_HOME_VENDOR%\%%F
IF EXIST "%PLUGIN_ROOT%\Binaries\ThirdParty\NNELiteRTNpuQualcomm\QAIRT.provenance.txt" >>"%CURMANIFEST%" ECHO ReconcileFile=%PLUGIN_ROOT%\Binaries\ThirdParty\NNELiteRTNpuQualcomm\QAIRT.provenance.txt
ECHO   [ok] AotHostQualcomm staged in-tree ^(submission is TPS-gated -- do not submit before clearance^).
EXIT /B 0

:aot_build_target
REM Arg 1 = the CMake target. cl.exe cannot WRITE outputs past MAX_PATH (the
REM LongPathsEnabled registry switch does not cover its output-file handling),
REM and the deepest XNNPACK microkernel .obj under <working dir>\aot-host
REM exceeds 260 chars (C1083 "Cannot open compiler generated file: ''"). Build
REM through a SUBST drive alias of the working dir so every tool sees short
REM paths; reuse a matching stale alias (stable letter keeps the CMake cache
REM valid), drop it after.
SET "AOT_DRIVE="
SET "AOT_DRIVE_CREATED="
REM subst prints "Z:\: => <target>"; tokens=1* + strip "=> " so a target
REM containing spaces survives intact (tokens=1,3 clipped it at the first one).
FOR /F "tokens=1*" %%A IN ('subst 2^>NUL') DO (
	SET "SUBST_TARGET=%%B"
	IF DEFINED SUBST_TARGET IF /I "!SUBST_TARGET:~3!"=="%WORKING_DIR%" SET "AOT_DRIVE=%%~dA"
)
IF NOT DEFINED AOT_DRIVE FOR %%L IN (B A Y X W V U T S R Q O N M L K J I H G) DO (
	IF NOT DEFINED AOT_DRIVE IF NOT EXIST %%L:\ (
		SUBST %%L: "%WORKING_DIR%" >NUL 2>&1 && ( SET "AOT_DRIVE=%%L:" & SET "AOT_DRIVE_CREATED=1" )
	)
)
IF NOT DEFINED AOT_DRIVE ( ECHO   [X] no free drive letter to SUBST-alias "%WORKING_DIR%". 1>&2 & EXIT /B 1 )
ECHO   [alias] %AOT_DRIVE% =^> "%WORKING_DIR%" ^(cl.exe MAX_PATH^)
CALL :aot_host_compile "%AOT_DRIVE%" "%~1"
SET "AOT_RC=%ERRORLEVEL%"
REM Drop the alias only if this run created it -- a reused caller-owned SUBST
REM must survive the build.
IF DEFINED AOT_DRIVE_CREATED SUBST %AOT_DRIVE% /D >NUL 2>&1
EXIT /B %AOT_RC%

:aot_host_compile
REM Arg 1 = the SUBST alias of the working dir, arg 2 = the CMake target. vcvars
REM x64 inside this label's SETLOCAL: the CALL-return implies ENDLOCAL, so the
REM MSVC env never leaks into later phases. Configure -S/-B through the alias so
REM both source and build paths stay short (ninja depfiles + obj outputs).
SETLOCAL
SET "AD=%~1"
SET "AOT_TARGET=%~2"
REM A stale FETCHCONTENT_FULLY_DISCONNECTED=ON left in an existing CMake cache
REM blocks every FetchContent download (cache vars persist); -U it up front.
SET "NETWORK_CONFIGURE_ARG=-UFETCHCONTENT_FULLY_DISCONNECTED"
IF NOT DEFINED VCVARSALL_PATH CALL :find_vcvarsall
IF NOT DEFINED VCVARSALL_PATH ( ECHO   [X] vcvarsall.bat not found; set VCVARSALL_PATH. 1>&2 & EXIT /B 1 )
CALL "%VCVARSALL_PATH%" x64 >NUL || ( ECHO   [X] vcvarsall x64 failed. 1>&2 & EXIT /B 1 )

ECHO   [1/3] configure ^(Ninja + cl, NPU on, isolated build dir^)
REM Vendor SDK headers reach only the vendor targets' compile (patch 06 removed
REM every upstream implicit fetch: QAIRT, NeuroPilot, LiteCore). QAIRT headers
REM pass only when the Qualcomm token was requested -- a set QAIRT_SDK_ROOT env
REM alone must not flip an AotHost-only configure to Qualcomm-enabled. EVERY
REM configure -Us every vendor cache var a prior configure may have left, else
REM a stale value (or force-enabled vendor toggle) re-enables that vendor; the
REM Qualcomm configure then re-defines just QAIRT_HEADERS_DIR (the -D after
REM the -U wins -- CMake applies them left to right).
SET "VENDOR_CONFIGURE_ARG=-UQAIRT_HEADERS_DIR -UQAIRT_HEADERS_URL -UQAIRT_GIT_REPO -UQAIRT_HEADERS_SUBDIR -ULITERT_ENABLE_QUALCOMM -UNEUROPILOT_HEADERS_DIR -UNEUROPILOT_HEADERS_URL -UNEUROPILOT_GIT_REPO -ULITECORE_HEADERS_DIR -ULITECORE_HEADERS_URL -ULITECORE_GIT_REPO -ULITERT_ENABLE_SAMSUNG"
IF DEFINED BUILD_AOTHOST_QUALCOMM IF DEFINED QAIRT_SDK_ROOT SET "VENDOR_CONFIGURE_ARG=%VENDOR_CONFIGURE_ARG% -DQAIRT_HEADERS_DIR="%QAIRT_SDK_ROOT%\include\QNN""
cmake -S "%AD%\litert-org\litert" -B "%AD%\aot-host" -G Ninja ^
  -DCMAKE_BUILD_TYPE=Release ^
  -DCMAKE_C_COMPILER=cl ^
  -DCMAKE_CXX_COMPILER=cl ^
  -DCMAKE_POLICY_VERSION_MINIMUM=3.5 ^
  -DLITERT_ENABLE_NPU=ON ^
  -DLITERT_ENABLE_GPU=OFF ^
  -DLITERT_AUTO_BUILD_TFLITE=ON ^
  -DLITERT_DISABLE_KLEIDIAI=ON ^
  %NETWORK_CONFIGURE_ARG% ^
  %VENDOR_CONFIGURE_ARG% || ( ECHO   [X] AotHost configure failed. 1>&2 & EXIT /B 1 )

IF EXIST "%AD%\aot-host\tflite_build\tensorflow-src" (
	IF NOT EXIST "%AD%\aot-host\tflite_build\tensorflow-src\.git" ( ECHO   [X] tensorflow-src exists without .git; TensorFlow.Commit cannot be verified -- clean the build dir. 1>&2 & EXIT /B 1 )
	CALL :tf_pin_check "%AD%\aot-host\tflite_build\tensorflow-src" || EXIT /B 1
) ELSE (
	REM AUTO_BUILD_TFLITE=ON always fetches TensorFlow: a missing checkout means
	REM the LiteRT CMake layout moved, and skipping would leave the pin unverified.
	ECHO   [X] TensorFlow checkout not found at aot-host\tflite_build\tensorflow-src; update the pin check for the new layout. 1>&2
	EXIT /B 1
)

ECHO   [2/3] build %AOT_TARGET%
cmake --build "%AD%\aot-host" --target %AOT_TARGET% || ( ECHO   [X] %AOT_TARGET% build failed. 1>&2 & EXIT /B 1 )
EXIT /B 0

:tf_pin_check
REM Arg 1 = the tensorflow-src checkout FetchContent resolved during configure.
REM Same contract as LiteRT.GitCommitSha: TODO_FILL discovers and prints the
REM commit for paste-back; a real value verifies and fails closed on mismatch.
SETLOCAL
FOR /F %%H IN ('git -C "%~1" rev-parse HEAD') DO SET "TF_HEAD=%%H"
IF NOT DEFINED TF_HEAD ( ECHO   [X] cannot resolve the TensorFlow commit in "%~1". 1>&2 & EXIT /B 1 )
IF NOT DEFINED M_TensorFlow_Commit ( ECHO   [X] VersionManifest.txt TensorFlow.Commit is missing or empty ^(expected a commit sha, or TODO_FILL to discover one^). 1>&2 & EXIT /B 1 )
IF /I "%M_TensorFlow_Commit%"=="TODO_FILL" (
	ECHO   [note] resolved TensorFlow commit %TF_HEAD% -- paste into VersionManifest.txt TensorFlow.Commit
	EXIT /B 0
)
ECHO %TF_HEAD% | findstr /b /i "%M_TensorFlow_Commit%" >NUL || (
	ECHO   [X] fetched TensorFlow %TF_HEAD% != manifest TensorFlow.Commit %M_TensorFlow_Commit%. 1>&2
	EXIT /B 1
)
EXIT /B 0

:aot_stage_one
REM Arg 1 = source file, arg 2 = destination dir. A previously staged copy may
REM be read-only (synced from P4); clear the bit so the overwrite succeeds. On
REM the in-tree path the ReconcileFile pass then opens it for edit; the flat
REM dev stage is never reconciled (P4 is off and its manifest carries no
REM ReconcileFile entries).
IF NOT EXIST "%~1" ( ECHO   [X] missing AotHost deliverable "%~1". 1>&2 & EXIT /B 1 )
IF NOT EXIST "%~2" MKDIR "%~2"
IF EXIST "%~2\%~nx1" attrib -R "%~2\%~nx1" >NUL 2>&1
COPY /Y "%~1" "%~2\" >NUL || ( ECHO   [X] copy failed: %~1 -^> %~2 1>&2 & EXIT /B 1 )
ECHO        + %~nx1 -^> %~2
EXIT /B 0

:find_vcvarsall
REM Same probe _Preflight.bat uses -- needed when BuildLiteRT.bat runs standalone
REM (the front door exports VCVARSALL_PATH past preflight).
FOR %%E IN (Enterprise Professional Community BuildTools) DO (
	IF EXIST "C:\Program Files\Microsoft Visual Studio\2022\%%E\VC\Auxiliary\Build\vcvarsall.bat" (
		SET "VCVARSALL_PATH=C:\Program Files\Microsoft Visual Studio\2022\%%E\VC\Auxiliary\Build\vcvarsall.bat"
		GOTO :eof
	)
)
GOTO :eof


REM ===========================================================================
REM Artifact manifest for the Win64/Android prebuilt phases. The installer
REM consumes these (and the console-written ones) so it holds no platform paths.
REM Console phases write their own manifests (their lib sets differ).
REM
REM Manifest line grammar (also honored from console manifests):
REM   Platform=<name>
REM   ReconcileDir=<absolute dir>     p4 reconcile target (build wrote here in place)
REM   ReconcileFile=<absolute file>   exact-file reconcile, add/edit ONLY (no -d) --
REM                                   for deliverables staged beside submitted
REM                                   binaries where a directory reconcile could
REM                                   open unintended deletes (AotHost)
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
IF /I "%CP%"=="AotHost" (
	REM Exact staged files only -- NEVER a directory wipe: the in-tree homes
	REM also hold submitted binaries and metadata files. Wipe only the homes
	REM THIS run restages: a flat run never writes the in-tree homes, so wiping
	REM them there would silently delete P4-synced binaries it cannot rebuild.
	REM The shared aot-host build tree goes in both modes, but only ONCE per
	REM run: when both halves are requested with -clean, the second half's
	REM clean must not destroy the tree the first half just rebuilt (the
	REM non-clean flow reconfigures that same tree in place).
	IF NOT DEFINED AOT_STAGE_DIR FOR %%F IN (LiteRtAot.dll LiteRt.dll) DO CALL :wipe "%AOT_HOME_LITERT%\%%F"
	IF NOT DEFINED AOT_STAGE_DIR CALL :wipe "%AOT_HEADER_HOME%\LiteRtAot.h"
	IF DEFINED AOT_STAGE_DIR FOR %%F IN (LiteRtAot.dll LiteRt.dll) DO CALL :wipe "%AOT_STAGE_DIR%\%%F"
	IF NOT DEFINED AOT_TREE_WIPED ( SET "AOT_TREE_WIPED=1" & CALL :wipe "%WORKING_DIR%\aot-host" )
	EXIT /B 0
)
IF /I "%CP%"=="AotHostQualcomm" (
	IF NOT DEFINED AOT_STAGE_DIR FOR %%F IN (LiteRtCompilerPlugin_Qualcomm.dll QnnHtp.dll HtpPrepare.dll QnnSystem.dll) DO CALL :wipe "%AOT_HOME_VENDOR%\%%F"
	IF DEFINED AOT_STAGE_DIR FOR %%F IN (LiteRtCompilerPlugin_Qualcomm.dll QnnHtp.dll HtpPrepare.dll QnnSystem.dll) DO CALL :wipe "%AOT_STAGE_DIR%\%%F"
	REM Shared aot-host tree: once per run -- see the AotHost branch above.
	IF NOT DEFINED AOT_TREE_WIPED ( SET "AOT_TREE_WIPED=1" & CALL :wipe "%WORKING_DIR%\aot-host" )
	EXIT /B 0
)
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
