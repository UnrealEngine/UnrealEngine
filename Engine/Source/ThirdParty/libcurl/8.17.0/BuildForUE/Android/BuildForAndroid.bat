@rem Copyright Epic Games, Inc. All Rights Reserved.
@echo off
setlocal

set LIBCURL_VERSION=8.17.0
set ZLIB_VERSION=1.3
set NGHTTP2_VERSION=1.64.0

rem Must stay in step with TargetUsesOpenSSL3() in OpenSSL.Build.cs: libcurl is
rem compiled against OpenSSL's headers, and the 3.x headers turned
rem SSL_get_peer_certificate/EVP_PKEY_id into macros, so a libcurl built against
rem 1.1.1t will not link against 3.x (and vice versa).
set OPENSSL_VERSION=3.5.9

rem Optional first argument limits which architecture is built: "arm64", "x64",
rem or omitted for both. UAT_ARGS, if set, is passed to RunUAT before the command
rem (for example "-NoCompile" when other script projects in the workspace do not build).
set TARGET_ARCH=%~1
if not defined TARGET_ARCH set TARGET_ARCH=all
if /i not "%TARGET_ARCH%"=="all" if /i not "%TARGET_ARCH%"=="arm64" if /i not "%TARGET_ARCH%"=="x64" goto :BadArch

rem The UE Android toolchain file reads the NDK location from ANDROID_NDK_ROOT.
if not defined NDKROOT goto :NoNdk
set ANDROID_NDK_ROOT=%NDKROOT%

set ENGINE_ROOT=%~dp0..\..\..\..\..\..
set THIRDPARTY_ROOT=%ENGINE_ROOT%\Source\ThirdParty

rem Only the source archive is checked in, so unpack it before building. It must
rem not go into <version>\Intermediate: BuildCMakeLib deletes that directory when
rem it finishes. The source is unpacked and patched afresh on every run, so a
rem changed patch or an earlier failed run never leaves stale source behind.
set SOURCE_ARCHIVE=%THIRDPARTY_ROOT%\libcurl\%LIBCURL_VERSION%\curl-%LIBCURL_VERSION%.zip
set SOURCE_ROOT=%ENGINE_ROOT%\Intermediate\ThirdPartySource\libcurl-Android
set SOURCE_DIR=%SOURCE_ROOT%\curl-%LIBCURL_VERSION%

if not exist "%SOURCE_ARCHIVE%" goto :NoArchive
echo Extracting %SOURCE_ARCHIVE% ...
if exist "%SOURCE_ROOT%" rmdir /s /q "%SOURCE_ROOT%"
mkdir "%SOURCE_ROOT%" || exit /b 1
rem Use Windows' bundled bsdtar explicitly: a GNU tar earlier on PATH (MSYS/Git)
rem reads the "D:" drive prefix as a remote host and fails.
"%SystemRoot%\System32\tar.exe" -xf "%SOURCE_ARCHIVE%" -C "%SOURCE_ROOT%" || exit /b 1
if not exist "%SOURCE_DIR%\CMakeLists.txt" goto :NoSource

rem The archive is upstream source. Epic's changes live as patches next to it and
rem have to be applied before building, or the libraries lose the hooks declared
rem in include\curl\curl.h and the connection fixes. Needs git on PATH.
set PATCH_DIR=%THIRDPARTY_ROOT%\libcurl\patches\curl-%LIBCURL_VERSION%
call :ApplyPatches || goto :PatchFailed

rem Common CMake arguments (without ENABLE_DEBUG)
set CMAKE_COMMON_ARGUMENTS=-DCMAKE_C_FLAGS="-DNGHTTP2_STATICLIB=1" -DUSE_NGHTTP2=ON -DCURL_USE_OPENSSL=ON -DBUILD_CURL_EXE=OFF -DCURL_DISABLE_LDAP=ON -DCURL_DISABLE_LDAPS=ON -DBUILD_SHARED_LIBS=OFF -DCMAKE_FIND_USE_SYSTEM_ENVIRONMENT_PATH=OFF -DCURL_USE_LIBPSL=OFF -DANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON

rem BuildCMakeLib writes into <LibOutputPath>\Android\<Arch>\<Config>, which for
rem "lib" is where the 1.1.1t libraries live. Build into a staging folder instead
rem and copy the results into the OpenSSL-<version> subfolder that libcurl.Build.cs
rem reads through OpenSSL.GetDependentLibrarySubdirectory(). The staging folder
rem sits next to the unpacked source, so each workspace has its own.
set STAGE_DIR=%SOURCE_ROOT%\stage

if /i not "%TARGET_ARCH%"=="x64" call :BuildArch ARM64 || exit /b 1
if /i not "%TARGET_ARCH%"=="arm64" call :BuildArch x64 || exit /b 1
rmdir /s /q "%SOURCE_ROOT%"
exit /b 0

rem :BuildArch <AndroidArch>
:BuildArch
set ARCH=%~1
set CMAKE_OPENSSL_ARGUMENTS=-DOPENSSL_CRYPTO_LIBRARY=%THIRDPARTY_ROOT%\OpenSSL\%OPENSSL_VERSION%\lib\Android\%ARCH%\libcrypto.a -DOPENSSL_SSL_LIBRARY=%THIRDPARTY_ROOT%\OpenSSL\%OPENSSL_VERSION%\lib\Android\%ARCH%\libssl.a -DOPENSSL_INCLUDE_DIR=%THIRDPARTY_ROOT%\OpenSSL\%OPENSSL_VERSION%\include\Android -DOPENSSL_USE_STATIC_LIBS=ON
set CMAKE_ZLIB_ARGUMENTS=-DZLIB_LIBRARY=%THIRDPARTY_ROOT%\zlib\%ZLIB_VERSION%\lib\Android\%ARCH%\Release\libz.a -DZLIB_INCLUDE_DIR=%THIRDPARTY_ROOT%\zlib\%ZLIB_VERSION%\include
set CMAKE_NGHTTP2_ARGUMENTS=-DNGHTTP2_LIBRARY=%THIRDPARTY_ROOT%\nghttp2\%NGHTTP2_VERSION%\lib\Android\%ARCH%\Release\libnghttp2.a -DNGHTTP2_INCLUDE_DIR=%THIRDPARTY_ROOT%\nghttp2\%NGHTTP2_VERSION%\include

if exist "%STAGE_DIR%" rmdir /s /q "%STAGE_DIR%"

rem Build Debug with ENABLE_DEBUG=ON (enables DEBUGBUILD macro and curl_global_assert_handler)
call "%ENGINE_ROOT%\Build\BatchFiles\RunUAT.bat" %UAT_ARGS% BuildCMakeLib -TargetPlatform=Android -TargetArchitecture=%ARCH% -TargetLib=libcurl -TargetLibVersion=%LIBCURL_VERSION% -TargetLibSourcePath="%SOURCE_DIR%" -TargetConfigs=Debug -LibOutputPath="%STAGE_DIR%" -CMakeGenerator=Makefile -CMakeAdditionalArguments="%CMAKE_COMMON_ARGUMENTS% -DENABLE_DEBUG=ON %CMAKE_OPENSSL_ARGUMENTS% %CMAKE_ZLIB_ARGUMENTS% %CMAKE_NGHTTP2_ARGUMENTS%" -SkipCreateChangelist || exit /b 1

rem Build Release without ENABLE_DEBUG
call "%ENGINE_ROOT%\Build\BatchFiles\RunUAT.bat" %UAT_ARGS% BuildCMakeLib -TargetPlatform=Android -TargetArchitecture=%ARCH% -TargetLib=libcurl -TargetLibVersion=%LIBCURL_VERSION% -TargetLibSourcePath="%SOURCE_DIR%" -TargetConfigs=Release -LibOutputPath="%STAGE_DIR%" -CMakeGenerator=Makefile -CMakeAdditionalArguments="%CMAKE_COMMON_ARGUMENTS% %CMAKE_OPENSSL_ARGUMENTS% %CMAKE_ZLIB_ARGUMENTS% %CMAKE_NGHTTP2_ARGUMENTS%" -SkipCreateChangelist || exit /b 1

set LIBCURL_OUT=%THIRDPARTY_ROOT%\libcurl\%LIBCURL_VERSION%\lib\Android\%ARCH%
for %%C in (Debug Release) do (
	if not exist "%LIBCURL_OUT%\%%C\OpenSSL-%OPENSSL_VERSION%" mkdir "%LIBCURL_OUT%\%%C\OpenSSL-%OPENSSL_VERSION%"
	rem Previously built libraries are read-only until opened in Perforce, and copy
	rem cannot overwrite a read-only file.
	attrib -r "%LIBCURL_OUT%\%%C\OpenSSL-%OPENSSL_VERSION%\*" >nul 2>nul
	copy /y "%STAGE_DIR%\Android\%ARCH%\%%C\*.a" "%LIBCURL_OUT%\%%C\OpenSSL-%OPENSSL_VERSION%\" >nul || exit /b 1
)
rmdir /s /q "%STAGE_DIR%"
exit /b 0

:ApplyPatches
if not exist "%PATCH_DIR%\*.patch" goto :NoPatches
for %%P in ("%PATCH_DIR%\*.patch") do call :ApplyPatch "%%~fP" "%%~nxP" || exit /b 1
rem git apply skips files it considers outside its working tree without failing,
rem so confirm a patched declaration is really there.
findstr /c:"curl_set_settimetree" "%SOURCE_DIR%\include\curl\curl.h" >nul || exit /b 1
exit /b 0

:ApplyPatch
echo Applying %~2 ...
rem The patches are checked out with CRLF line endings and the source is LF, so
rem strip the carriage returns into a copy and apply that. The paths reach
rem PowerShell through the environment, so no character in them needs escaping.
set "PATCH_IN=%~1"
set "PATCH_OUT=%SOURCE_ROOT%\%~2"
powershell -NoProfile -Command "[IO.File]::WriteAllText($env:PATCH_OUT, [IO.File]::ReadAllText($env:PATCH_IN).Replace([string][char]13, ''))" || exit /b 1
git -C "%SOURCE_DIR%" apply -p0 "%PATCH_OUT%" || exit /b 1
exit /b 0

:BadArch
echo ERROR: unknown architecture "%TARGET_ARCH%" (expected arm64 or x64).
exit /b 1

:NoNdk
echo ERROR: NDKROOT is not set. Point it at the NDK the engine builds with.
exit /b 1

:NoPatches
echo ERROR: No patches found in %PATCH_DIR%
exit /b 1

:PatchFailed
echo ERROR: Failed to apply the patches in %PATCH_DIR% to %SOURCE_DIR%
exit /b 1

:NoArchive
echo ERROR: Source archive not found: %SOURCE_ARCHIVE%
exit /b 1

:NoSource
echo ERROR: Expected curl source with a CMakeLists.txt at %SOURCE_DIR%
exit /b 1
