@REM Copyright Epic Games, Inc. All Rights Reserved.
@REM Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
@ECHO OFF
SETLOCAL EnableExtensions EnableDelayedExpansion
REM ============================================================================
REM  VendorCcSdk.bat [-verify] -- (re)vendor the LiteRT C++ SDK source tree.
REM
REM  Fetches + SHA-verifies litert_cc_sdk.zip (committed at the NNELiteRTCxx
REM  module root, manifest LiteRT.CcSdk.Url/.Sha256), then hands it to
REM  vendor_cc_sdk.py, which lays the zip's litert/ subtree across the two
REM  consumer modules per a fixed partition rule and applies the <any> patch:
REM    NNELiteRTCxx/litert/      .cc sources + cc/ wrappers + core/
REM    NNELiteRT/Internal/litert/ c/ C-API headers + build_common/
REM
REM  Default      : rewrite the committed trees (run on an SDK bump, then p4
REM                 reconcile the two trees + the zip into a CL).
REM  -verify      : diff a temp re-vendor against the committed trees and touch
REM                 nothing -- the reproducibility guard (wired into BuildLiteRT).
REM ============================================================================

SET "VERIFY="
FOR %%A IN (%*) DO (
	IF /I "%%~A"=="-verify" SET "VERIFY=--verify"
	IF /I "%%~A"=="-help"  GOTO :usage
	IF /I "%%~A"=="-h"     GOTO :usage
)

CALL "%~dp0_ReadManifest.bat" || EXIT /B 1

REM Anchors (mirror BuildLiteRT.bat).
FOR %%I IN ("%~dp0..\..")                       DO SET "EXTBUILD_DIR=%%~fI"
FOR %%I IN ("%~dp0..\..\..\..")                 DO SET "PLUGIN_ROOT=%%~fI"
FOR %%I IN ("%~dp0..\..\..\..\..\..\..\..")     DO SET "ENGINE_ROOT=%%~fI"
SET "THIRDPARTY=%PLUGIN_ROOT%\Source\ThirdParty"
SET "CXX_ROOT=%THIRDPARTY%\NNELiteRTCxx"
SET "INTERNAL_ROOT=%THIRDPARTY%\NNELiteRT\Internal"
SET "ZIP=%CXX_ROOT%\litert_cc_sdk.zip"
SET "PATCH_DIR=%EXTBUILD_DIR%\Patch\VendoredHeaders"
SET "PY=%~dp0vendor_cc_sdk.py"

REM Version dir tracks the LiteRT release (GitTag minus the leading 'v').
SET "CXX_VERSION=%M_LiteRT_GitTag%"
IF /I "%CXX_VERSION:~0,1%"=="v" SET "CXX_VERSION=%CXX_VERSION:~1%"
SET "CMAKELISTS=%CXX_ROOT%\%CXX_VERSION%\CMakeLists.txt"

REM Prefer the engine's bundled Python; fall back to PATH.
CALL "%ENGINE_ROOT%\Source\ThirdParty\Python3\PythonVersions.bat" Win64 >NUL 2>&1
SET "PYTHON=%PYTHON_EXE%"
IF NOT EXIST "%PYTHON%" SET "PYTHON=python"

ECHO.
IF DEFINED VERIFY ( ECHO #### Verify vendored LiteRT C++ SDK ) ELSE ( ECHO #### Vendor LiteRT C++ SDK ^(%M_LiteRT_GitTag%^) )

REM Fetch (if missing) + always SHA-verify the source zip. Committed in P4, so a
REM clean sync makes this offline + network-free; fail-closed on hash mismatch.
CALL "%~dp0_Download.bat" "%M_LiteRT_CcSdk_Url%" "%ZIP%" "%M_LiteRT_CcSdk_Sha256%" || EXIT /B 1

REM Default mode rewrites synced (read-only) P4 files in place; clear the bit.
IF NOT DEFINED VERIFY (
	attrib -R "%CXX_ROOT%\litert\*" /S >NUL 2>&1
	attrib -R "%INTERNAL_ROOT%\litert\*" /S >NUL 2>&1
)

"%PYTHON%" "%PY%" --zip "%ZIP%" --cxx "%CXX_ROOT%" --internal "%INTERNAL_ROOT%" --patch-dir "%PATCH_DIR%" --cmakelists "%CMAKELISTS%" %VERIFY%
SET "RC=!errorlevel!"

IF %RC% neq 0 ( ECHO #### FAILED ^(exit %RC%^) 1>&2 & ENDLOCAL & EXIT /B %RC% )
IF NOT DEFINED VERIFY ECHO   [next] p4 reconcile the two litert/ trees + the zip into your CL.
ECHO #### DONE
ENDLOCAL & EXIT /B 0

:usage
ECHO Usage: VendorCcSdk.bat [-verify^|-help]
ECHO   (default)  rewrite NNELiteRTCxx/litert + NNELiteRT/Internal/litert from the pinned zip
ECHO   -verify    diff a temp re-vendor against the committed trees; change nothing
ENDLOCAL & EXIT /B 0
