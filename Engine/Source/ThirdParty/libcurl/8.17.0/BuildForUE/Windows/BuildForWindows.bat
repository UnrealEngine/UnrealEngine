@rem Copyright Epic Games, Inc. All Rights Reserved.
@echo off

set LIBCURL_VERSION=8.17.0
set ZLIB_VERSION=1.3
set NGHTTP2_VERSION=1.64.0

rem OpenSSL is migrated per-architecture (see OpenSSL.Build.cs). These must stay
rem in step with TargetUsesOpenSSL3() in OpenSSL.Build.cs: libcurl bakes the
rem OpenSSL it was compiled against into the .lib, and the 3.x headers turned
rem SSL_get_peer_certificate/EVP_PKEY_id into macros, so a libcurl built against
rem 1.1.1t will not link against 3.x (and vice versa).
set OPENSSL_VERSION_X64=3.5.9
set OPENSSL_VERSION_ARM64=3.5.9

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
rem directory when it finishes. The source is unpacked and patched afresh on every
rem run, so a changed patch or an earlier failed run never leaves stale source behind.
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
set CMAKE_COMMON_ARGUMENTS=-DCMAKE_C_FLAGS='-DNGHTTP2_STATICLIB=1 /Zi' -DUSE_NGHTTP2=ON -DCURL_USE_OPENSSL=ON -DBUILD_CURL_EXE=OFF -DCURL_DISABLE_LDAP=ON -DCURL_DISABLE_LDAPS=ON -DBUILD_SHARED_LIBS=OFF -DSHARE_LIB_OBJECT=OFF -DCMAKE_FIND_USE_SYSTEM_ENVIRONMENT_PATH=OFF -DCURL_USE_LIBPSL=OFF

rem Win64 x64 builds
if /i "%TARGET_ARCH%"=="arm64" goto :Arm64

rem OpenSSL 3.x drops the "VS2015" level that 1.1.1t carries under Win64.
set CMAKE_OPENSSL_ARGUMENTS=-DOPENSSL_ROOT_DIR=%THIRDPARTY_ROOT%\OpenSSL\%OPENSSL_VERSION_X64%\lib\Win64\Release -DOPENSSL_INCLUDE_DIR=%THIRDPARTY_ROOT%\OpenSSL\%OPENSSL_VERSION_X64%\include\Win64 -DOPENSSL_USE_STATIC_LIBS=ON
set CMAKE_ZLIB_ARGUMENTS=-DZLIB_ROOT=%THIRDPARTY_ROOT%\zlib\%ZLIB_VERSION%\lib\Win64\Release -DZLIB_INCLUDE_DIR=%THIRDPARTY_ROOT%\zlib\%ZLIB_VERSION%\include
set CMAKE_NGHTTP2_ARGUMENTS=-DNGHTTP2_LIBRARY=%THIRDPARTY_ROOT%\nghttp2\%NGHTTP2_VERSION%\lib\Win64\Release\nghttp2.lib -DNGHTTP2_INCLUDE_DIR=%THIRDPARTY_ROOT%\nghttp2\%NGHTTP2_VERSION%\include

rem BuildCMakeLib writes into <LibOutputPath>\Win64\<Config>, which for "lib" is
rem where the 1.1.1t libraries live. libcurl is compiled against OpenSSL's headers,
rem so a build is only valid for the OpenSSL version it was built with. Build into
rem a staging folder instead and copy the results into the OpenSSL-<version>
rem subfolder that libcurl.Build.cs reads through
rem OpenSSL.GetDependentLibrarySubdirectory(). The staging folder sits next to the
rem unpacked source, so each workspace has its own.
set STAGE_DIR=%SOURCE_ROOT%\stage
if exist "%STAGE_DIR%" rmdir /s /q "%STAGE_DIR%"

rem Build Debug with ENABLE_DEBUG=ON (enables DEBUGBUILD macro and curl_global_assert_handler)
call "%ENGINE_ROOT%\Build\BatchFiles\RunUAT.bat" BuildCMakeLib -TargetPlatform=Win64 -TargetLib=libcurl -TargetLibVersion=%LIBCURL_VERSION% -TargetLibSourcePath="%SOURCE_DIR%" -TargetConfigs=Debug -LibOutputPath="%STAGE_DIR%" -CMakeGenerator=VS2022 -CMakeAdditionalArguments="%CMAKE_COMMON_ARGUMENTS% -DENABLE_DEBUG=ON %CMAKE_OPENSSL_ARGUMENTS% %CMAKE_ZLIB_ARGUMENTS% %CMAKE_NGHTTP2_ARGUMENTS%" -SkipCreateChangelist || exit /b

rem Build Release without ENABLE_DEBUG
call "%ENGINE_ROOT%\Build\BatchFiles\RunUAT.bat" BuildCMakeLib -TargetPlatform=Win64 -TargetLib=libcurl -TargetLibVersion=%LIBCURL_VERSION% -TargetLibSourcePath="%SOURCE_DIR%" -TargetConfigs=Release -LibOutputPath="%STAGE_DIR%" -CMakeGenerator=VS2022 -CMakeAdditionalArguments="%CMAKE_COMMON_ARGUMENTS% %CMAKE_OPENSSL_ARGUMENTS% %CMAKE_ZLIB_ARGUMENTS% %CMAKE_NGHTTP2_ARGUMENTS%" -SkipCreateChangelist || exit /b

set LIBCURL_X64_OUT=%THIRDPARTY_ROOT%\libcurl\%LIBCURL_VERSION%\lib\Win64
for %%C in (Debug Release) do (
	if not exist "%LIBCURL_X64_OUT%\%%C\OpenSSL-%OPENSSL_VERSION_X64%" mkdir "%LIBCURL_X64_OUT%\%%C\OpenSSL-%OPENSSL_VERSION_X64%"
	rem Previously built libraries are read-only until opened in Perforce, and copy
	rem cannot overwrite a read-only file.
	attrib -r "%LIBCURL_X64_OUT%\%%C\OpenSSL-%OPENSSL_VERSION_X64%\*" >nul 2>nul
	copy /y "%STAGE_DIR%\Win64\%%C\*.lib" "%LIBCURL_X64_OUT%\%%C\OpenSSL-%OPENSSL_VERSION_X64%\" >nul || exit /b 1
	copy /y "%STAGE_DIR%\Win64\%%C\*.pdb" "%LIBCURL_X64_OUT%\%%C\OpenSSL-%OPENSSL_VERSION_X64%\" >nul || exit /b 1
)
rmdir /s /q "%STAGE_DIR%"


rem Now do it all again for Arm64!

:Arm64
if /i "%TARGET_ARCH%"=="x64" goto :Done

set CMAKE_OPENSSL_ARGUMENTS=-DOPENSSL_ROOT_DIR=%THIRDPARTY_ROOT%\OpenSSL\%OPENSSL_VERSION_ARM64%\lib\WinArm64\Release -DOPENSSL_INCLUDE_DIR=%THIRDPARTY_ROOT%\OpenSSL\%OPENSSL_VERSION_ARM64%\include\WinArm64 -DOPENSSL_USE_STATIC_LIBS=ON
set CMAKE_ZLIB_ARGUMENTS=-DZLIB_ROOT=%THIRDPARTY_ROOT%\zlib\%ZLIB_VERSION%\lib\Win64\arm64\Release -DZLIB_INCLUDE_DIR=%THIRDPARTY_ROOT%\zlib\%ZLIB_VERSION%\include
set CMAKE_NGHTTP2_ARGUMENTS=-DNGHTTP2_LIBRARY=%THIRDPARTY_ROOT%\nghttp2\%NGHTTP2_VERSION%\lib\Win64\arm64\Release\nghttp2.lib -DNGHTTP2_INCLUDE_DIR=%THIRDPARTY_ROOT%\nghttp2\%NGHTTP2_VERSION%\include

rem Staged and copied into an OpenSSL-<version> subfolder for the same reason as
rem x64 above: the flat lib\Win64\arm64\<Config> holds the 1.1.1t build.
set STAGE_DIR=%SOURCE_ROOT%\stage
if exist "%STAGE_DIR%" rmdir /s /q "%STAGE_DIR%"

rem Build Debug with ENABLE_DEBUG=ON for Arm64
call "%ENGINE_ROOT%\Build\BatchFiles\RunUAT.bat" BuildCMakeLib -TargetPlatform=Win64 -TargetArchitecture=Arm64 -TargetLib=libcurl -TargetLibVersion=%LIBCURL_VERSION% -TargetLibSourcePath="%SOURCE_DIR%" -TargetConfigs=Debug -LibOutputPath="%STAGE_DIR%" -CMakeGenerator=VS2022 -CMakeAdditionalArguments="%CMAKE_COMMON_ARGUMENTS% -DENABLE_DEBUG=ON %CMAKE_OPENSSL_ARGUMENTS% %CMAKE_ZLIB_ARGUMENTS% %CMAKE_NGHTTP2_ARGUMENTS%" -SkipCreateChangelist || exit /b

rem Build Release without ENABLE_DEBUG for Arm64
call "%ENGINE_ROOT%\Build\BatchFiles\RunUAT.bat" BuildCMakeLib -TargetPlatform=Win64 -TargetArchitecture=Arm64 -TargetLib=libcurl -TargetLibVersion=%LIBCURL_VERSION% -TargetLibSourcePath="%SOURCE_DIR%" -TargetConfigs=Release -LibOutputPath="%STAGE_DIR%" -CMakeGenerator=VS2022 -CMakeAdditionalArguments="%CMAKE_COMMON_ARGUMENTS% %CMAKE_OPENSSL_ARGUMENTS% %CMAKE_ZLIB_ARGUMENTS% %CMAKE_NGHTTP2_ARGUMENTS%" -SkipCreateChangelist || exit /b

set LIBCURL_ARM64_OUT=%THIRDPARTY_ROOT%\libcurl\%LIBCURL_VERSION%\lib\Win64\arm64
for %%C in (Debug Release) do (
	if not exist "%LIBCURL_ARM64_OUT%\%%C\OpenSSL-%OPENSSL_VERSION_ARM64%" mkdir "%LIBCURL_ARM64_OUT%\%%C\OpenSSL-%OPENSSL_VERSION_ARM64%"
	attrib -r "%LIBCURL_ARM64_OUT%\%%C\OpenSSL-%OPENSSL_VERSION_ARM64%\*" >nul 2>nul
	copy /y "%STAGE_DIR%\Win64\arm64\%%C\*.lib" "%LIBCURL_ARM64_OUT%\%%C\OpenSSL-%OPENSSL_VERSION_ARM64%\" >nul || exit /b 1
	copy /y "%STAGE_DIR%\Win64\arm64\%%C\*.pdb" "%LIBCURL_ARM64_OUT%\%%C\OpenSSL-%OPENSSL_VERSION_ARM64%\" >nul || exit /b 1
)
rmdir /s /q "%STAGE_DIR%"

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
