@rem Copyright Epic Games, Inc. All Rights Reserved.
@echo off
setlocal

rem ---------------------------------------------------------------------------
rem Builds OpenSSL for Windows, Release and Debug, for one architecture:
rem   BuildForWindows.bat [x64 or arm64]      (default x64)
rem x64 goes to Win64 and arm64 to WinArm64, the folders OpenSSL.Build.cs reads.
rem
rem Unlike most UE third-party libraries this does NOT go through
rem "RunUAT BuildCMakeLib": OpenSSL ships no CMakeLists.txt. It is configured by
rem its own Perl "Configure" script and built with nmake, so we drive that
rem directly and then stage the results into the layout OpenSSL.Build.cs expects.
rem
rem Prerequisites (not provided by the engine):
rem   * Native Windows Perl - Strawberry Perl or ActiveState.
rem     Cygwin/MSYS perl will NOT work; it emits unix-style paths that break nmake.
rem   * NASM, for the optimized x64 assembly crypto routines. arm64 does not need
rem     it: OpenSSL's VC-WIN64-ARM target has no assembly and builds the plain C
rem     routines (configuration.h defines OPENSSL_NO_ASM).
rem   * Visual Studio 2022 with the C++ x64 toolchain, plus the ARM64 one for arm64.
rem ---------------------------------------------------------------------------

set OPENSSL_VERSION=3.5.9

set TARGET_ARCH=%~1
if not defined TARGET_ARCH set TARGET_ARCH=x64
rem PLATFORM_SUBDIR is the folder OpenSSL.Build.cs reads, OPENSSL_TARGET the
rem Configure target and VCVARS_ARCH the vcvarsall argument (arm64 is cross
rem compiled from an x64 host).
if /i "%TARGET_ARCH%"=="x64" (
	set PLATFORM_SUBDIR=Win64
	set OPENSSL_TARGET=VC-WIN64A
	set VCVARS_ARCH=x64
	set "VS_REQUIRES=Microsoft.VisualStudio.Component.VC.Tools.x86.x64"
	set "VS_TOOLCHAIN=x64"
) else if /i "%TARGET_ARCH%"=="arm64" (
	set PLATFORM_SUBDIR=WinArm64
	set OPENSSL_TARGET=VC-WIN64-ARM
	set VCVARS_ARCH=x64_arm64
	set "VS_REQUIRES=Microsoft.VisualStudio.Component.VC.Tools.x86.x64 Microsoft.VisualStudio.Component.VC.Tools.ARM64"
	set "VS_TOOLCHAIN=x64 and ARM64"
) else (
	echo ERROR: Unknown architecture "%TARGET_ARCH%". Use x64 or arm64.
	exit /b 1
)

set ENGINE_ROOT=%~dp0..\..\..\..\..\..
set THIRDPARTY_ROOT=%ENGINE_ROOT%\Source\ThirdParty
set OPENSSL_ROOT=%THIRDPARTY_ROOT%\OpenSSL\%OPENSSL_VERSION%

rem 1.1.1t keeps its x64 headers/libs under a "Win64\VS2015" folder. That level is
rem dropped here: the MSVC ABI has been stable since VS2015, so it only ever held
rem one build and every supported toolchain resolved to it. OpenSSL.Build.cs omits
rem it for 3.x to match. The headers are per architecture, not shared: Configure
rem writes architecture-specific values into them.

set SOURCE_ARCHIVE=%OPENSSL_ROOT%\openssl-%OPENSSL_VERSION%.tar.gz
rem Scratch lives under Engine\Intermediate, not inside OpenSSL\%OPENSSL_VERSION%.
rem The extracted source plus two build trees come to roughly 750 MB, and the
rem ThirdParty tree is under revision control with no .p4ignore covering it - left
rem in place it turns up in anybody's "p4 reconcile".
set INTERMEDIATE_ROOT=%ENGINE_ROOT%\Intermediate\ThirdPartyBuild\OpenSSL\%OPENSSL_VERSION%\%PLATFORM_SUBDIR%
set SOURCE_DIR=%INTERMEDIATE_ROOT%\openssl-%OPENSSL_VERSION%
set STAGE_ROOT=%INTERMEDIATE_ROOT%\Stage

set OUTPUT_INC=%OPENSSL_ROOT%\include\%PLATFORM_SUBDIR%
set OUTPUT_LIB=%OPENSSL_ROOT%\lib\%PLATFORM_SUBDIR%

rem Configure bakes --prefix and --openssldir into the library as the compile-time
rem OPENSSLDIR, ENGINESDIR and MODULESDIR. Those are not merely defaults for the
rem build: FSslManager::InitializeSsl loads <OPENSSLDIR>\openssl.cnf at runtime,
rem and OpenSSL will load providers and engines named by that file. They must
rem therefore point somewhere an unprivileged user cannot write. If they pointed
rem at a build directory - say under a workspace on a secondary drive, where a
rem standard user can usually create folders at the root - any local user could
rem plant a config that every shipped process reads, weakening TLS defaults at
rem best and loading a DLL at worst.
rem
rem C:\Windows is what the 1.1.1t build used, for the same reason. Nothing is
rem installed there: the build is staged elsewhere with DESTDIR, which the
rem generated makefile applies to the install destination only (it joins
rem DESTDIR with the path minus its drive letter) and never to the compiled-in
rem defines. So the library says C:\Windows while the files land under Stage.
set OPENSSL_CONFIG_DIR=C:\Windows

rem Configure options shared by both configurations:
rem   no-shared           - UE links OpenSSL statically
rem   no-tests/apps/docs  - we only consume the libraries
rem   no-module           - no dynamically loadable providers; everything built in
rem The ENGINE API is deliberately left enabled: it is deprecated in 3.x but
rem several UE modules (PlatformCrypto, CryptoKeys) still reference ENGINE_*.
set CONFIGURE_COMMON=%OPENSSL_TARGET% no-shared no-tests no-apps no-docs no-module

rem --- Locate a native Windows perl -------------------------------------------
set PERL_EXE=
if exist "C:\Strawberry\perl\bin\perl.exe" set PERL_EXE=C:\Strawberry\perl\bin\perl.exe
if not defined PERL_EXE (
	for /f "delims=" %%i in ('where perl 2^>nul') do if not defined PERL_EXE set PERL_EXE=%%i
)
if not defined PERL_EXE (
	echo ERROR: No perl found. Install Strawberry Perl ^(winget install StrawberryPerl.StrawberryPerl^).
	exit /b 1
)
echo Using perl: %PERL_EXE%

rem --- Locate NASM -------------------------------------------------------------
if /i not "%TARGET_ARCH%"=="x64" goto :NasmFound
rem Note: PATH here can contain parentheses (e.g. "Program Files (x86)", platform
rem SDK entries), so it must never be expanded inside a parenthesised block.
where nasm >nul 2>nul
if not errorlevel 1 goto :NasmFound
if not exist "%ProgramFiles%\NASM\nasm.exe" (
	echo ERROR: nasm not found. Install NASM ^(winget install NASM.NASM^).
	exit /b 1
)
set "PATH=%ProgramFiles%\NASM;%PATH%"
:NasmFound

rem --- Set up the MSVC environment ----------------------------------------------
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (
	echo ERROR: vswhere.exe not found; is Visual Studio installed?
	exit /b 1
)
rem vswhere lives under "Program Files (x86)". Those parentheses break cmd's
rem parsing of a `for /f ... in (...)` block, so route the result via a temp file.
set VS_PATH=
set "VSPATH_TMP=%TEMP%\openssl_vspath_%RANDOM%.txt"
"%VSWHERE%" -latest -products * -requires %VS_REQUIRES% -property installationPath > "%VSPATH_TMP%" 2>nul
if exist "%VSPATH_TMP%" set /p VS_PATH=<"%VSPATH_TMP%"
del /q "%VSPATH_TMP%" 2>nul
if not defined VS_PATH (
	echo ERROR: No Visual Studio install with the C++ %VS_TOOLCHAIN% toolchains was found.
	exit /b 1
)
call "%VS_PATH%\VC\Auxiliary\Build\vcvarsall.bat" %VCVARS_ARCH% || exit /b 1

rem --- Extract the source ------------------------------------------------------
if not exist "%SOURCE_ARCHIVE%" (
	echo ERROR: Source archive not found: %SOURCE_ARCHIVE%
	exit /b 1
)
if exist "%INTERMEDIATE_ROOT%" rmdir /s /q "%INTERMEDIATE_ROOT%"
mkdir "%INTERMEDIATE_ROOT%" || exit /b 1
echo Extracting %SOURCE_ARCHIVE% ...
rem Use Windows' bundled bsdtar explicitly: a GNU tar earlier on PATH (MSYS/Git)
rem reads the "D:" drive prefix as a remote host and fails.
"%SystemRoot%\System32\tar.exe" -xf "%SOURCE_ARCHIVE%" -C "%INTERMEDIATE_ROOT%" || exit /b 1
if not exist "%SOURCE_DIR%" (
	echo ERROR: Expected extracted source at %SOURCE_DIR%
	exit /b 1
)

rem --- Build both configurations ----------------------------------------------
call :BuildConfig Release "" || exit /b 1
call :BuildConfig Debug "--debug" || exit /b 1

rem --- Stage headers and libraries --------------------------------------------
rem Previously staged files are read-only in a clean workspace, because Perforce
rem has not been told to open them, and rmdir will not remove those. Without
rem clearing the attribute the rmdir fails, the following mkdir fails because the
rem directory still exists, and the build exits with no indication of why.
echo Staging headers to %OUTPUT_INC% ...
if exist "%OUTPUT_INC%" attrib -r "%OUTPUT_INC%\*" /s /d >nul 2>nul
if exist "%OUTPUT_INC%" rmdir /s /q "%OUTPUT_INC%"
if exist "%OUTPUT_INC%" (
	echo ERROR: could not remove %OUTPUT_INC%. Check the files are not checked out or in use.
	exit /b 1
)
mkdir "%OUTPUT_INC%" || exit /b 1
rem The "Windows" component below is not a platform folder: DESTDIR joins its
rem value with the install prefix minus the drive letter, and the prefix is
rem C:\Windows, so install_dev lands everything under <stage>\<config>\Windows.
xcopy /s /i /y /q "%STAGE_ROOT%\Release\Windows\include\openssl" "%OUTPUT_INC%\openssl" >nul || exit /b 1

for %%C in (Release Debug) do (
	echo Staging %%C libraries to %OUTPUT_LIB%\%%C ...
	if exist "%OUTPUT_LIB%\%%C" attrib -r "%OUTPUT_LIB%\%%C\*" /s /d >nul 2>nul
	if exist "%OUTPUT_LIB%\%%C" rmdir /s /q "%OUTPUT_LIB%\%%C"
	if exist "%OUTPUT_LIB%\%%C" (
		echo ERROR: could not remove %OUTPUT_LIB%\%%C. Check the files are not checked out or in use.
		exit /b 1
	)
	mkdir "%OUTPUT_LIB%\%%C" || exit /b 1
	copy /y "%STAGE_ROOT%\%%C\Windows\lib\libssl.lib"    "%OUTPUT_LIB%\%%C\" >nul || exit /b 1
	copy /y "%STAGE_ROOT%\%%C\Windows\lib\libcrypto.lib" "%OUTPUT_LIB%\%%C\" >nul || exit /b 1
)

echo.
echo OpenSSL %OPENSSL_VERSION% %PLATFORM_SUBDIR% build complete.
echo   Headers:   %OUTPUT_INC%
echo   Libraries: %OUTPUT_LIB%
exit /b 0

rem ============================================================================
rem :BuildConfig <ConfigName> <ExtraConfigureArgs>
rem ============================================================================
:BuildConfig
set CONFIG_NAME=%~1
set CONFIG_ARGS=%~2
set BUILD_DIR=%INTERMEDIATE_ROOT%\Build\%CONFIG_NAME%
set PREFIX_DIR=%STAGE_ROOT%\%CONFIG_NAME%

echo.
echo ======================================================
echo Building OpenSSL %OPENSSL_VERSION% %PLATFORM_SUBDIR% %CONFIG_NAME%
echo ======================================================

mkdir "%BUILD_DIR%" 2>nul
pushd "%BUILD_DIR%" || exit /b 1

rem OpenSSL supports out-of-tree builds: run Configure from the build directory
rem and point it at the source tree.
"%PERL_EXE%" "%SOURCE_DIR%\Configure" %CONFIGURE_COMMON% %CONFIG_ARGS% --prefix="%OPENSSL_CONFIG_DIR%" --openssldir="%OPENSSL_CONFIG_DIR%"
if errorlevel 1 ( popd & echo ERROR: Configure failed for %CONFIG_NAME% & exit /b 1 )

nmake
if errorlevel 1 ( popd & echo ERROR: nmake failed for %CONFIG_NAME% & exit /b 1 )

rem install_dev installs just the headers and import/static libraries.
nmake install_dev DESTDIR="%PREFIX_DIR%"
if errorlevel 1 ( popd & echo ERROR: nmake install_dev failed for %CONFIG_NAME% & exit /b 1 )

popd

exit /b 0
