@rem Copyright Epic Games, Inc. All Rights Reserved.
@echo off

set LIBCURL_VERSION=8.17.0
set ZLIB_VERSION=1.3
set NGHTTP2_VERSION=1.64.0

rem OpenSSL is migrated per-architecture (see OpenSSL.Build.cs). x86_64 is on the
rem 3.5 LTS series; aarch64 stays on 1.1.1t until a 3.x build of it exists. These
rem must stay in step with TargetUsesOpenSSL3() in OpenSSL.Build.cs: libcurl is
rem compiled against OpenSSL's headers, and the 3.x headers turned
rem SSL_get_peer_certificate/EVP_PKEY_id into macros, so a libcurl built against
rem 1.1.1t will not link against 3.x (and vice versa).
set OPENSSL_VERSION_X64=3.5.9
set OPENSSL_VERSION_ARM64=1.1.1t

rem Optional first argument limits which architecture is built: "x64", "arm64",
rem or omitted for both. UAT_ARGS, if set, is passed to RunUAT before the command
rem (for example "-NoCompile" when other script projects in the workspace do not build).
set TARGET_ARCH=%~1
if not defined TARGET_ARCH set TARGET_ARCH=all

set ENGINE_ROOT=%~dp0..\..\..\..\..\..
set THIRDPARTY_ROOT=%ENGINE_ROOT%\Source\ThirdParty

rem Only the source archive is checked in, so unpack it before building. It must
rem not go into <version>\Intermediate: BuildCMakeLib deletes that directory when
rem it finishes. The source is unpacked and patched afresh on every run, so a
rem changed patch or an earlier failed run never leaves stale source behind.
set SOURCE_ARCHIVE=%THIRDPARTY_ROOT%\libcurl\%LIBCURL_VERSION%\curl-%LIBCURL_VERSION%.zip
set SOURCE_ROOT=%ENGINE_ROOT%\Intermediate\ThirdPartySource\libcurl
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
set CMAKE_COMMON_ARGUMENTS=-DCMAKE_C_FLAGS="-DNGHTTP2_STATICLIB=1" -DUSE_NGHTTP2=ON -DCURL_USE_OPENSSL=ON -DBUILD_CURL_EXE=OFF -DCURL_DISABLE_LDAP=ON -DCURL_DISABLE_LDAPS=ON -DBUILD_SHARED_LIBS=OFF -DCMAKE_FIND_USE_SYSTEM_ENVIRONMENT_PATH=OFF -DCURL_USE_LIBPSL=OFF

if /i "%TARGET_ARCH%"=="arm64" goto :Arm64

rem x86_64-unknown-linux-gnu builds
set ARCH=x86_64-unknown-linux-gnu
set CMAKE_OPENSSL_ARGUMENTS=-DOPENSSL_CRYPTO_LIBRARY=%THIRDPARTY_ROOT%\OpenSSL\%OPENSSL_VERSION_X64%\lib\Unix\%ARCH%\libcrypto.a -DOPENSSL_SSL_LIBRARY=%THIRDPARTY_ROOT%\OpenSSL\%OPENSSL_VERSION_X64%\lib\Unix\%ARCH%\libssl.a -DOPENSSL_INCLUDE_DIR=%THIRDPARTY_ROOT%\OpenSSL\%OPENSSL_VERSION_X64%\include\Unix -DOPENSSL_USE_STATIC_LIBS=ON
set CMAKE_ZLIB_ARGUMENTS=-DZLIB_LIBRARY=%THIRDPARTY_ROOT%\zlib\%ZLIB_VERSION%\lib\Unix\%ARCH%\Release\libz.a -DZLIB_INCLUDE_DIR=%THIRDPARTY_ROOT%\zlib\%ZLIB_VERSION%\include
set CMAKE_NGHTTP2_ARGUMENTS=-DNGHTTP2_LIBRARY=%THIRDPARTY_ROOT%\nghttp2\%NGHTTP2_VERSION%\lib\Unix\%ARCH%\Release\libnghttp2.a -DNGHTTP2_INCLUDE_DIR=%THIRDPARTY_ROOT%\nghttp2\%NGHTTP2_VERSION%\include

rem BuildCMakeLib writes into <LibOutputPath>\Unix\<Arch>\<Config>, which for
rem "lib" is where the 1.1.1t libraries live. Build into a staging folder instead
rem and copy the results into the OpenSSL-<version> subfolder that libcurl.Build.cs
rem reads through OpenSSL.GetDependentLibrarySubdirectory(). The staging folder
rem sits next to the unpacked source, so each workspace has its own.
set STAGE_DIR=%SOURCE_ROOT%\stage
if exist "%STAGE_DIR%" rmdir /s /q "%STAGE_DIR%"

rem Build Debug with ENABLE_DEBUG=ON (enables DEBUGBUILD macro and curl_global_assert_handler)
call "%ENGINE_ROOT%\Build\BatchFiles\RunUAT.bat" %UAT_ARGS% BuildCMakeLib -TargetPlatform=Unix -TargetArchitecture=%ARCH% -TargetLib=libcurl -TargetLibVersion=%LIBCURL_VERSION% -TargetLibSourcePath="%SOURCE_DIR%" -TargetConfigs=Debug -LibOutputPath="%STAGE_DIR%" -CMakeGenerator=Makefile -CMakeAdditionalArguments="%CMAKE_COMMON_ARGUMENTS% -DENABLE_DEBUG=ON %CMAKE_OPENSSL_ARGUMENTS% %CMAKE_ZLIB_ARGUMENTS% %CMAKE_NGHTTP2_ARGUMENTS%" -SkipCreateChangelist || exit /b

rem Build Release without ENABLE_DEBUG
call "%ENGINE_ROOT%\Build\BatchFiles\RunUAT.bat" %UAT_ARGS% BuildCMakeLib -TargetPlatform=Unix -TargetArchitecture=%ARCH% -TargetLib=libcurl -TargetLibVersion=%LIBCURL_VERSION% -TargetLibSourcePath="%SOURCE_DIR%" -TargetConfigs=Release -LibOutputPath="%STAGE_DIR%" -CMakeGenerator=Makefile -CMakeAdditionalArguments="%CMAKE_COMMON_ARGUMENTS% %CMAKE_OPENSSL_ARGUMENTS% %CMAKE_ZLIB_ARGUMENTS% %CMAKE_NGHTTP2_ARGUMENTS%" -SkipCreateChangelist || exit /b

set LIBCURL_X64_OUT=%THIRDPARTY_ROOT%\libcurl\%LIBCURL_VERSION%\lib\Unix\%ARCH%
for %%C in (Debug Release) do (
	if not exist "%LIBCURL_X64_OUT%\%%C\OpenSSL-%OPENSSL_VERSION_X64%" mkdir "%LIBCURL_X64_OUT%\%%C\OpenSSL-%OPENSSL_VERSION_X64%"
	rem Previously built libraries are read-only until opened in Perforce, and copy
	rem cannot overwrite a read-only file.
	attrib -r "%LIBCURL_X64_OUT%\%%C\OpenSSL-%OPENSSL_VERSION_X64%\*" >nul 2>nul
	copy /y "%STAGE_DIR%\Unix\%ARCH%\%%C\*.a" "%LIBCURL_X64_OUT%\%%C\OpenSSL-%OPENSSL_VERSION_X64%\" >nul || exit /b 1
)
rmdir /s /q "%STAGE_DIR%"

:Arm64
if /i "%TARGET_ARCH%"=="x64" goto :Done

rem aarch64-unknown-linux-gnueabi builds. aarch64 has only ever had one OpenSSL
rem version and keeps the flat layout.
set ARCH=aarch64-unknown-linux-gnueabi
set CMAKE_OPENSSL_ARGUMENTS=-DOPENSSL_CRYPTO_LIBRARY=%THIRDPARTY_ROOT%\OpenSSL\%OPENSSL_VERSION_ARM64%\lib\Unix\%ARCH%\libcrypto.a -DOPENSSL_SSL_LIBRARY=%THIRDPARTY_ROOT%\OpenSSL\%OPENSSL_VERSION_ARM64%\lib\Unix\%ARCH%\libssl.a -DOPENSSL_INCLUDE_DIR=%THIRDPARTY_ROOT%\OpenSSL\%OPENSSL_VERSION_ARM64%\include\Unix -DOPENSSL_USE_STATIC_LIBS=ON
set CMAKE_ZLIB_ARGUMENTS=-DZLIB_LIBRARY=%THIRDPARTY_ROOT%\zlib\%ZLIB_VERSION%\lib\Unix\%ARCH%\Release\libz.a -DZLIB_INCLUDE_DIR=%THIRDPARTY_ROOT%\zlib\%ZLIB_VERSION%\include
set CMAKE_NGHTTP2_ARGUMENTS=-DNGHTTP2_LIBRARY=%THIRDPARTY_ROOT%\nghttp2\%NGHTTP2_VERSION%\lib\Unix\%ARCH%\Release\libnghttp2.a -DNGHTTP2_INCLUDE_DIR=%THIRDPARTY_ROOT%\nghttp2\%NGHTTP2_VERSION%\include

rem Build Debug with ENABLE_DEBUG=ON for aarch64
call "%ENGINE_ROOT%\Build\BatchFiles\RunUAT.bat" %UAT_ARGS% BuildCMakeLib -TargetPlatform=Unix -TargetArchitecture=%ARCH% -TargetLib=libcurl -TargetLibVersion=%LIBCURL_VERSION% -TargetLibSourcePath="%SOURCE_DIR%" -TargetConfigs=Debug -LibOutputPath=lib -CMakeGenerator=Makefile -CMakeAdditionalArguments="%CMAKE_COMMON_ARGUMENTS% -DENABLE_DEBUG=ON %CMAKE_OPENSSL_ARGUMENTS% %CMAKE_ZLIB_ARGUMENTS% %CMAKE_NGHTTP2_ARGUMENTS%" -SkipCreateChangelist || exit /b

rem Build Release without ENABLE_DEBUG for aarch64
call "%ENGINE_ROOT%\Build\BatchFiles\RunUAT.bat" %UAT_ARGS% BuildCMakeLib -TargetPlatform=Unix -TargetArchitecture=%ARCH% -TargetLib=libcurl -TargetLibVersion=%LIBCURL_VERSION% -TargetLibSourcePath="%SOURCE_DIR%" -TargetConfigs=Release -LibOutputPath=lib -CMakeGenerator=Makefile -CMakeAdditionalArguments="%CMAKE_COMMON_ARGUMENTS% %CMAKE_OPENSSL_ARGUMENTS% %CMAKE_ZLIB_ARGUMENTS% %CMAKE_NGHTTP2_ARGUMENTS%" -SkipCreateChangelist || exit /b

:Done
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
