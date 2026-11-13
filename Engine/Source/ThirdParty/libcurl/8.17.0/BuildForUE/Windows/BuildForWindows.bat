@rem Copyright Epic Games, Inc. All Rights Reserved.
@echo off

set LIBCURL_VERSION=8.17.0
set ZLIB_VERSION=1.3
set NGHTTP2_VERSION=1.64.0

rem OpenSSL is migrated per-architecture (see OpenSSL.Build.cs). x64 is
rem on the 3.5 LTS series; Arm64 stays on 1.1.1t until a WinArm64 build of 3.x
rem exists. These must stay in step with UsesOpenSSL3() in OpenSSL.Build.cs:
rem libcurl bakes the OpenSSL it was compiled against into the .lib, and the 3.x
rem headers turned SSL_get_peer_certificate/EVP_PKEY_id into macros, so a libcurl
rem built against 1.1.1t will not link against 3.x (and vice versa).
set OPENSSL_VERSION_X64=3.5.9
set OPENSSL_VERSION_ARM64=1.1.1t

rem Optional first argument limits which architecture is built: "x64", "arm64",
rem or omitted for both.
set TARGET_ARCH=%~1
if not defined TARGET_ARCH set TARGET_ARCH=all

set ENGINE_ROOT=%~dp0..\..\..\..\..\..
set THIRDPARTY_ROOT=%ENGINE_ROOT%\Source\ThirdParty

rem Only the source archive is checked in, so unpack it before building.
rem BuildCMakeLib needs a tree containing curl's CMakeLists.txt; -TargetLibSourcePath
rem points it there while the libraries still land under this version folder (the
rem output paths derive from the target lib root, not from the source path).
rem It must NOT be unpacked into <version>\Intermediate: BuildCMakeLib deletes that
rem directory when it finishes.
set SOURCE_ARCHIVE=%THIRDPARTY_ROOT%\libcurl\%LIBCURL_VERSION%\curl-%LIBCURL_VERSION%.zip
set SOURCE_ROOT=%ENGINE_ROOT%\Intermediate\ThirdPartySource\libcurl
set SOURCE_DIR=%SOURCE_ROOT%\curl-%LIBCURL_VERSION%

if not exist "%SOURCE_DIR%\CMakeLists.txt" (
	if not exist "%SOURCE_ARCHIVE%" goto :NoArchive
	echo Extracting %SOURCE_ARCHIVE% ...
	if exist "%SOURCE_ROOT%" rmdir /s /q "%SOURCE_ROOT%"
	mkdir "%SOURCE_ROOT%" || exit /b 1
	rem Use Windows' bundled bsdtar explicitly: a GNU tar earlier on PATH (MSYS/Git)
	rem reads the "D:" drive prefix as a remote host and fails.
	"%SystemRoot%\System32\tar.exe" -xf "%SOURCE_ARCHIVE%" -C "%SOURCE_ROOT%" || exit /b 1
)
if not exist "%SOURCE_DIR%\CMakeLists.txt" goto :NoSource

rem Common CMake arguments (without ENABLE_DEBUG)
set CMAKE_COMMON_ARGUMENTS=-DCMAKE_C_FLAGS='-DNGHTTP2_STATICLIB=1 /Zi' -DUSE_NGHTTP2=ON -DCURL_USE_OPENSSL=ON -DBUILD_CURL_EXE=OFF -DCURL_DISABLE_LDAP=ON -DCURL_DISABLE_LDAPS=ON -DBUILD_SHARED_LIBS=OFF -DSHARE_LIB_OBJECT=OFF -DCMAKE_FIND_USE_SYSTEM_ENVIRONMENT_PATH=OFF -DCURL_USE_LIBPSL=OFF

rem Win64 x64 builds
if /i "%TARGET_ARCH%"=="arm64" goto :Arm64

rem OpenSSL 3.x drops the "VS2015" level that 1.1.1t carries under Win64; the
rem WinArm64 paths below still point at 1.1.1t, which never had one.
set CMAKE_OPENSSL_ARGUMENTS=-DOPENSSL_ROOT_DIR=%THIRDPARTY_ROOT%\OpenSSL\%OPENSSL_VERSION_X64%\lib\Win64\Release -DOPENSSL_INCLUDE_DIR=%THIRDPARTY_ROOT%\OpenSSL\%OPENSSL_VERSION_X64%\include\Win64 -DOPENSSL_USE_STATIC_LIBS=ON
set CMAKE_ZLIB_ARGUMENTS=-DZLIB_ROOT=%THIRDPARTY_ROOT%\zlib\%ZLIB_VERSION%\lib\Win64\Release -DZLIB_INCLUDE_DIR=%THIRDPARTY_ROOT%\zlib\%ZLIB_VERSION%\include
set CMAKE_NGHTTP2_ARGUMENTS=-DNGHTTP2_LIBRARY=%THIRDPARTY_ROOT%\nghttp2\%NGHTTP2_VERSION%\lib\Win64\Release\nghttp2.lib -DNGHTTP2_INCLUDE_DIR=%THIRDPARTY_ROOT%\nghttp2\%NGHTTP2_VERSION%\include

rem TODO: BuildCMakeLib writes straight into the flat lib\Win64\<Config> folders,
rem which also hold the 1.1.1t libraries. The x64 builds below overwrite those,
rem and the move loop after them then carries the results into the
rem OpenSSL-%OPENSSL_VERSION_X64% subfolder, leaving the flat folders without the
rem 1.1.1t libraries that libcurl.Build.cs still resolves for every other target.
rem Until the build is staged somewhere else first, restore them from Perforce
rem after running this ("p4 sync -f" or "p4 revert" on lib\Win64\Debug\*.lib,
rem lib\Win64\Release\*.lib and their .pdb files).

rem Build Debug with ENABLE_DEBUG=ON (enables DEBUGBUILD macro and curl_global_assert_handler)
call "%ENGINE_ROOT%\Build\BatchFiles\RunUAT.bat" BuildCMakeLib -TargetPlatform=Win64 -TargetLib=libcurl -TargetLibVersion=%LIBCURL_VERSION% -TargetLibSourcePath="%SOURCE_DIR%" -TargetConfigs=Debug -LibOutputPath=lib -CMakeGenerator=VS2022 -CMakeAdditionalArguments="%CMAKE_COMMON_ARGUMENTS% -DENABLE_DEBUG=ON %CMAKE_OPENSSL_ARGUMENTS% %CMAKE_ZLIB_ARGUMENTS% %CMAKE_NGHTTP2_ARGUMENTS%" -SkipCreateChangelist || exit /b

rem Build Release without ENABLE_DEBUG
call "%ENGINE_ROOT%\Build\BatchFiles\RunUAT.bat" BuildCMakeLib -TargetPlatform=Win64 -TargetLib=libcurl -TargetLibVersion=%LIBCURL_VERSION% -TargetLibSourcePath="%SOURCE_DIR%" -TargetConfigs=Release -LibOutputPath=lib -CMakeGenerator=VS2022 -CMakeAdditionalArguments="%CMAKE_COMMON_ARGUMENTS% %CMAKE_OPENSSL_ARGUMENTS% %CMAKE_ZLIB_ARGUMENTS% %CMAKE_NGHTTP2_ARGUMENTS%" -SkipCreateChangelist || exit /b

rem BuildCMakeLib writes straight into lib\Win64\<Config>, but libcurl is compiled
rem against OpenSSL's headers and so a build is only valid for the OpenSSL version
rem it was built with. Move the results into a per-version folder so both can live
rem side by side and switching version in OpenSSL.Build.cs does not require
rem rebuilding libcurl. The folder name is derived from %OPENSSL_VERSION_X64% so it
rem cannot drift from what was actually linked; libcurl.Build.cs reads the matching
rem name from OpenSSL.GetDependentLibrarySubdirectory(). Arm64 below is untouched -
rem it has only ever had one OpenSSL version and keeps the flat layout.
set LIBCURL_X64_OUT=%THIRDPARTY_ROOT%\libcurl\%LIBCURL_VERSION%\lib\Win64
for %%C in (Debug Release) do (
	if not exist "%LIBCURL_X64_OUT%\%%C\OpenSSL-%OPENSSL_VERSION_X64%" mkdir "%LIBCURL_X64_OUT%\%%C\OpenSSL-%OPENSSL_VERSION_X64%"
	rem The previous build's libraries are still there and, in a clean workspace,
	rem are read-only because Perforce has not been told to open them. move /y
	rem cannot overwrite a read-only destination, so clear the attribute first or
	rem a routine rebuild stops here, before Arm64 has been built at all.
	attrib -r "%LIBCURL_X64_OUT%\%%C\OpenSSL-%OPENSSL_VERSION_X64%\*" >nul 2>nul
	move /y "%LIBCURL_X64_OUT%\%%C\*.lib" "%LIBCURL_X64_OUT%\%%C\OpenSSL-%OPENSSL_VERSION_X64%\" >nul || exit /b 1
	if exist "%LIBCURL_X64_OUT%\%%C\*.pdb" move /y "%LIBCURL_X64_OUT%\%%C\*.pdb" "%LIBCURL_X64_OUT%\%%C\OpenSSL-%OPENSSL_VERSION_X64%\" >nul
)


rem Now do it all again for Arm64!

:Arm64
if /i "%TARGET_ARCH%"=="x64" goto :Done

set CMAKE_OPENSSL_ARGUMENTS=-DOPENSSL_ROOT_DIR=%THIRDPARTY_ROOT%\OpenSSL\%OPENSSL_VERSION_ARM64%\lib\WinArm64\Release -DOPENSSL_INCLUDE_DIR=%THIRDPARTY_ROOT%\OpenSSL\%OPENSSL_VERSION_ARM64%\include\WinArm64 -DOPENSSL_USE_STATIC_LIBS=ON
set CMAKE_ZLIB_ARGUMENTS=-DZLIB_ROOT=%THIRDPARTY_ROOT%\zlib\%ZLIB_VERSION%\lib\Win64\arm64\Release -DZLIB_INCLUDE_DIR=%THIRDPARTY_ROOT%\zlib\%ZLIB_VERSION%\include
set CMAKE_NGHTTP2_ARGUMENTS=-DNGHTTP2_LIBRARY=%THIRDPARTY_ROOT%\nghttp2\%NGHTTP2_VERSION%\lib\Win64\arm64\Release\nghttp2.lib -DNGHTTP2_INCLUDE_DIR=%THIRDPARTY_ROOT%\nghttp2\%NGHTTP2_VERSION%\include

rem Build Debug with ENABLE_DEBUG=ON for Arm64
call "%ENGINE_ROOT%\Build\BatchFiles\RunUAT.bat" BuildCMakeLib -TargetPlatform=Win64 -TargetArchitecture=Arm64 -TargetLib=libcurl -TargetLibVersion=%LIBCURL_VERSION% -TargetLibSourcePath="%SOURCE_DIR%" -TargetConfigs=Debug -LibOutputPath=lib -CMakeGenerator=VS2022 -CMakeAdditionalArguments="%CMAKE_COMMON_ARGUMENTS% -DENABLE_DEBUG=ON %CMAKE_OPENSSL_ARGUMENTS% %CMAKE_ZLIB_ARGUMENTS% %CMAKE_NGHTTP2_ARGUMENTS%" -SkipCreateChangelist || exit /b

rem Build Release without ENABLE_DEBUG for Arm64
call "%ENGINE_ROOT%\Build\BatchFiles\RunUAT.bat" BuildCMakeLib -TargetPlatform=Win64 -TargetArchitecture=Arm64 -TargetLib=libcurl -TargetLibVersion=%LIBCURL_VERSION% -TargetLibSourcePath="%SOURCE_DIR%" -TargetConfigs=Release -LibOutputPath=lib -CMakeGenerator=VS2022 -CMakeAdditionalArguments="%CMAKE_COMMON_ARGUMENTS% %CMAKE_OPENSSL_ARGUMENTS% %CMAKE_ZLIB_ARGUMENTS% %CMAKE_NGHTTP2_ARGUMENTS%" -SkipCreateChangelist || exit /b

:Done
exit /b 0

:NoArchive
echo ERROR: Source archive not found: %SOURCE_ARCHIVE%
exit /b 1

:NoSource
echo ERROR: Expected curl source with a CMakeLists.txt at %SOURCE_DIR%
exit /b 1
