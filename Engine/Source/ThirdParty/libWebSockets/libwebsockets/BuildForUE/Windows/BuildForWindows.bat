@rem Copyright Epic Games, Inc. All Rights Reserved.
@echo off
setlocal

rem ---------------------------------------------------------------------------
rem Builds libWebSockets 3.0.0 for Windows, Release and Debug, for one
rem architecture.
rem
rem libWebSockets source is not checked in - only the built libraries and
rem headers are. Pass the path to an extracted source tree as the first argument,
rem or enter it when prompted. The optional second argument is the architecture,
rem x64 (the default) or arm64:
rem
rem   BuildForWindows.bat D:\src\libwebsockets
rem   BuildForWindows.bat D:\src\libwebsockets arm64
rem
rem Build from the Epic source tree, not from an upstream checkout:
rem
rem   //depot/3rdParty/libwebsocket/source/3.0/libwebsockets-3.0-stable/...@4598468
rem
rem That tree carries UE's own changes to libwebsockets, recorded in
rem ..\..\UEModifications-v3.0-stable.patch. An upstream build compiles and links
rem but is wrong at runtime: every wss:// connection fails, and IPv6-enabled
rem builds cannot reach an IPv4-only listener (see the LWS_IPV6 note below).
rem Fetch it with "p4 print -o" or from a workspace that maps that path.
rem
rem The revision matters too. The checked-in libraries correspond to CL 4598468;
rem later revisions change the public header. The tree is based on upstream
rem commit 5260a49e3bb37a7dfd670b41b4e3ed53114647e2 on v3.0-stable, partway
rem between v3.0.0 and v3.0.1, which is what the .patch file diffs against. A
rem library that disagrees with the header UE compiles against - v3.0.0 for
rem instance differs in LEJP_STRING_CHUNK and in several struct-affecting macros -
rem makes WebSocket connections hang instead of failing loudly.
rem
rem Verify after fetching that lib\libwebsockets.h matches the checked-in
rem include\Win64\VS2015\libwebsockets.h.
rem
rem Both architectures compile against the same checked-in headers, so they are
rem built with the same options and from the same source.
rem
rem NoMsgNoSignalRedefinition-v3.0.0.patch is not applied here - it only touches
rem an __APPLE__ block in lib/core/private.h.
rem ---------------------------------------------------------------------------

rem Keep in step with TargetUsesOpenSSL3() in OpenSSL.Build.cs. libWebSockets
rem bakes the OpenSSL it was compiled against into the .lib: 3.x turned
rem SSL_get_peer_certificate and EVP_PKEY_id into macros, so a library built
rem against 1.1.1t will not link against 3.x, and vice versa.
set OPENSSL_VERSION=3.5.9

set ENGINE_ROOT=%~dp0..\..\..\..\..\..
set THIRDPARTY_ROOT=%ENGINE_ROOT%\Source\ThirdParty
set LWS_ROOT=%THIRDPARTY_ROOT%\libWebSockets\libwebsockets

rem UE keeps x64 libraries under a "VS2015" folder - the MSVC ABI has been
rem stable since VS2015, so one build serves every supported toolchain - and
rem arm64 ones under "arm64". OPENSSL_SUBDIR is OpenSSL's own folder for the
rem architecture, and UAT_ARCH_ARG what BuildCMakeLib needs to cross compile.
set TARGET_ARCH=%~2
if not defined TARGET_ARCH set TARGET_ARCH=x64
if /i "%TARGET_ARCH%"=="x64" (
	set PLATFORM_SUBDIR=Win64\VS2015
	set OPENSSL_SUBDIR=Win64
	set UAT_ARCH_ARG=
) else if /i "%TARGET_ARCH%"=="arm64" (
	set PLATFORM_SUBDIR=Win64\arm64
	set OPENSSL_SUBDIR=WinArm64
	set UAT_ARCH_ARG=-TargetArchitecture=Arm64
) else (
	echo ERROR: Unknown architecture "%TARGET_ARCH%". Use x64 or arm64.
	exit /b 1
)

set LIBWEBSOCKETS_SRC=%~1
if not defined LIBWEBSOCKETS_SRC set /p LIBWEBSOCKETS_SRC= Enter path for libWebSockets source...
if not exist "%LIBWEBSOCKETS_SRC%\CMakeLists.txt" goto :NoSource

rem BuildCMakeLib writes its libraries to <TargetRootDir>\lib\<Platform>\<Config>,
rem with no slot for the VS2015 folder, so build into a scratch root and stage
rem the results afterwards. The scratch root must be outside the version folder:
rem BuildCMakeLib deletes <TargetRootDir>\Intermediate when it finishes.
set BUILD_ROOT=%ENGINE_ROOT%\Intermediate\ThirdPartyBuild\libWebSockets\%TARGET_ARCH%
set SOURCE_DIR=%BUILD_ROOT%\src

rem 3.0.0 calls add_custom_command(TARGET ...) without PRE_BUILD/PRE_LINK/
rem POST_BUILD. Old CMake defaulted to POST_BUILD; CMP0175 (CMake 3.31+) made it
rem an error, and BuildCMakeLib passes -DCMAKE_POLICY_VERSION_MINIMUM for the
rem bundled CMake, so the policy cannot be set back to OLD. The commands only
rem copy headers into the build tree, so say POST_BUILD explicitly. Work on a
rem copy so the source tree passed in is left untouched.
echo Copying source to %SOURCE_DIR% ...
if exist "%SOURCE_DIR%" rmdir /s /q "%SOURCE_DIR%"
robocopy "%LIBWEBSOCKETS_SRC%" "%SOURCE_DIR%" /e /njh /njs /ndl /nfl /np >nul
if errorlevel 8 goto :CopyFailed
rem Files that came from Perforce are read-only, and robocopy preserves that, so
rem the CMP0175 patch below would fail on the copy. Clear it on our own copy.
attrib -r "%SOURCE_DIR%\*" /s /d >nul 2>nul
rem The (?!\S) after the target name matters. Without it the engine backtracks
rem the \S+ one character at a time looking for a way to satisfy the second
rem lookahead, so "TARGET test-server\n POST_BUILD" matches with the name cut
rem short to "test-serve" and the result is "TARGET test-serve POST_BUILDr".
rem Anchoring the end of the token forces \S+ to take the whole name, leaving
rem calls that already say POST_BUILD alone. This only ever corrupted blocks
rem guarded by LWS_WITHOUT_TESTAPPS, which is ON, so the built library was never
rem affected - but the patched CMakeLists.txt was wrong.
echo Patching add_custom_command calls for CMP0175 ...
powershell -NoProfile -ExecutionPolicy Bypass -Command "$p='%SOURCE_DIR%\CMakeLists.txt'; $t=[IO.File]::ReadAllText($p); $t=[Text.RegularExpressions.Regex]::Replace($t,'add_custom_command\((\s*)TARGET\s+(\S+)(?!\S)(?!\s+(PRE_BUILD|PRE_LINK|POST_BUILD))','add_custom_command($1TARGET $2 POST_BUILD'); [IO.File]::WriteAllText($p,$t)" || exit /b 1

rem Only three of these differ from libwebsockets' own defaults - LWS_WITH_SHARED,
rem LWS_WITHOUT_TESTAPPS and CMAKE_INSTALL_PREFIX (which only feeds
rem LWS_INSTALL_DATADIR). The rest are pinned so that an upstream default change
rem cannot silently alter the ABI; they match the vendored lws_config.h.
rem
rem LWS_IPV6 stays ON (note: LWS_IPV6, not LWS_WITH_IPV6 - the latter is the
rem derived internal variable and passing it has no effect). It must match the
rem vendored lws_config.h, which defines LWS_WITH_IPV6.
rem
rem Upstream's IPv6 client connect path does not work on Windows: it asks for
rem AF_INET6 with AI_V4MAPPED, gets a v4-mapped address back as a genuine
rem AF_INET6 result, and connects an AF_INET6 socket to it, which Windows refuses
rem with WSAEADDRNOTAVAIL because IPV6_V6ONLY defaults to 1 and upstream never
rem clears it. That is why this must be built from the Epic source tree rather
rem than upstream: the tree carries a rewritten connect path (marked
rem "@UE4 BEGIN - connect using getaddrinfo results") that handles this. Building
rem from upstream and disabling IPv6 to dodge the problem would be a regression,
rem since the shipped libraries have always had IPv6 enabled.
rem
rem zlib is deliberately absent. It is only consumed via extensions and zip fops,
rem both of which are off, so LWS_WITH_ZLIB stays OFF and no zlib is linked.
rem CMAKE_INSTALL_PREFIX and LWS_OPENSSL_LIBRARIES are both declared as cache
rem entries of type PATH, and CMake rewrites every element of a PATH entry into an
rem absolute path against its working directory. Declaring the type as STRING on
rem the command line settles the entry before libwebsockets' set(... CACHE PATH)
rem runs, so the values are taken literally. Without this the install prefix turns
rem into "D:/Light/install" in LWS_INSTALL_DATADIR and - far worse - crypt32.lib
rem below becomes "D:\Light\crypt32.lib", which does not exist.
set CMAKE_ARGS=-DCMAKE_INSTALL_PREFIX:STRING=install
set CMAKE_ARGS=%CMAKE_ARGS% -DLWS_IPV6:BOOL=ON
set CMAKE_ARGS=%CMAKE_ARGS% -DLWS_WITH_STATIC:BOOL=ON -DLWS_WITH_SHARED:BOOL=OFF
set CMAKE_ARGS=%CMAKE_ARGS% -DLWS_WITHOUT_TESTAPPS:BOOL=ON
set CMAKE_ARGS=%CMAKE_ARGS% -DLWS_WITH_SSL:BOOL=ON -DLWS_SSL_CLIENT_USE_OS_CA_CERTS:BOOL=ON
set CMAKE_ARGS=%CMAKE_ARGS% -DLWS_WITH_MBEDTLS:BOOL=OFF -DLWS_WITH_WOLFSSL:BOOL=OFF -DLWS_WITH_BORINGSSL:BOOL=OFF
set CMAKE_ARGS=%CMAKE_ARGS% -DLWS_ROLE_H1:BOOL=ON -DLWS_ROLE_WS:BOOL=ON -DLWS_WITH_HTTP2:BOOL=OFF
set CMAKE_ARGS=%CMAKE_ARGS% -DLWS_WITHOUT_SERVER:BOOL=OFF -DLWS_WITHOUT_CLIENT:BOOL=OFF
set CMAKE_ARGS=%CMAKE_ARGS% -DLWS_WITHOUT_EXTENSIONS:BOOL=ON -DLWS_WITH_ZLIB:BOOL=OFF -DLWS_WITH_ZIP_FOPS:BOOL=OFF
set CMAKE_ARGS=%CMAKE_ARGS% -DLWS_WITH_LIBEV:BOOL=OFF -DLWS_WITH_LIBUV:BOOL=OFF -DLWS_WITH_LIBEVENT:BOOL=OFF
set CMAKE_ARGS=%CMAKE_ARGS% -DLWS_WITH_CGI:BOOL=OFF -DLWS_WITH_HTTP_PROXY:BOOL=OFF -DLWS_WITH_SOCKS5:BOOL=OFF
set CMAKE_ARGS=%CMAKE_ARGS% -DLWS_WITH_LWSWS:BOOL=OFF -DLWS_WITH_PLUGINS:BOOL=OFF

rem Always the Release OpenSSL, as libcurl's script also does. Two reasons:
rem BuildCMakeLib only substitutes ${TARGET_CONFIG} for single-config generators,
rem so with VS it would expand to nothing; and libWebSockets is a static library,
rem so OpenSSL is never actually linked here - these paths only feed the
rem CHECK_FUNCTION_EXISTS probes, which give the same answers either way.
rem
rem crypt32.lib is required even though nothing is really being linked: OpenSSL 3
rem resolves the system trust store through the Windows Cert* APIs, which 1.1.1t
rem did not, so without it every probe fails to link and the eleven
rem LWS_HAVE_<openssl api> macros come out undefined. The library would then
rem silently compile its pre-1.1 fallbacks while UE keeps compiling against the
rem checked-in include\Win64\VS2015\lws_config.h, which defines them - the two
rem disagree about the TLS code path and WebSocket connections never complete.
rem Compare the generated lws_config.h against the checked-in one after changing
rem anything here; only the LWS_HAVE_NEW_UV_VERSION_H comment should differ.
rem OPENSSL_SUBDIR, not %PLATFORM_SUBDIR%: libWebSockets keeps its own x64
rem libraries under Win64\VS2015, but OpenSSL 3.x drops that level and lives
rem directly under Win64 (and WinArm64).
set OPENSSL_INC=%THIRDPARTY_ROOT%\OpenSSL\%OPENSSL_VERSION%\include\%OPENSSL_SUBDIR%
set OPENSSL_LIB=%THIRDPARTY_ROOT%\OpenSSL\%OPENSSL_VERSION%\lib\%OPENSSL_SUBDIR%\Release
if not exist "%OPENSSL_INC%\openssl\ssl.h" (
	echo ERROR: OpenSSL headers not found at "%OPENSSL_INC%". Build OpenSSL first.
	exit /b 1
)

rem These end up inside -CMakeAdditionalArguments, which BuildCMakeLib appends to
rem one CMake command line, so a value containing a space would split into two
rem arguments. Use the 8.3 short name, which never contains spaces. Short-name
rem generation can be turned off per volume, so check rather than assume: a clear
rem error here beats a confusing CMake failure later.
for %%I in ("%OPENSSL_INC%") do set OPENSSL_INC=%%~sI
for %%I in ("%OPENSSL_LIB%") do set OPENSSL_LIB=%%~sI
if not "%OPENSSL_INC: =%"=="%OPENSSL_INC%" goto :OpenSSLPathHasSpaces
if not "%OPENSSL_LIB: =%"=="%OPENSSL_LIB%" goto :OpenSSLPathHasSpaces

rem Forward slashes, because a STRING cache entry is taken literally and CMake
rem reads "\L" in a path like D:\Light as an invalid character escape. A PATH
rem entry would have been normalised for us; a STRING one is not.
set OPENSSL_INC=%OPENSSL_INC:\=/%
set OPENSSL_LIB=%OPENSSL_LIB:\=/%
set CMAKE_OPENSSL_ARGUMENTS=-DLWS_OPENSSL_INCLUDE_DIRS=%OPENSSL_INC% -DLWS_OPENSSL_LIBRARIES:STRING=%OPENSSL_LIB%/libssl.lib;%OPENSSL_LIB%/libcrypto.lib;crypt32.lib

for %%C in (Release Debug) do call :BuildConfig %%C || exit /b 1

echo.
echo libWebSockets %TARGET_ARCH% build complete.
echo   Libraries: %LWS_ROOT%\lib\%PLATFORM_SUBDIR%
exit /b 0

rem ============================================================================
rem :BuildConfig <ConfigName>
rem ============================================================================
:BuildConfig
set CONFIG_NAME=%~1
set CONFIG_UPPER=RELEASE
if /i "%CONFIG_NAME%"=="Debug" set CONFIG_UPPER=DEBUG

set STAGE_FROM=%BUILD_ROOT%\lib\Win64\%CONFIG_NAME%
rem One staging folder per OpenSSL version. libWebSockets is compiled against
rem OpenSSL's headers, so a build is only valid for the version it was built with;
rem keeping both side by side means switching version in OpenSSL.Build.cs does not
rem require rebuilding this library. The folder name is derived from
rem %OPENSSL_VERSION% rather than hardcoded so it cannot drift from what was
rem actually linked. libWebSockets.Build.cs reads the matching name from
rem OpenSSL.GetDependentLibrarySubdirectory().
set STAGE_TO=%LWS_ROOT%\lib\%PLATFORM_SUBDIR%\%CONFIG_NAME%\OpenSSL-%OPENSSL_VERSION%

rem libWebSockets overwrites CMAKE_ARCHIVE_OUTPUT_DIRECTORY with its own build
rem tree, which BuildCMakeLib deletes when it finishes - so the library would
rem vanish before it could be staged. The per-configuration variant wins over the
rem plain one and libWebSockets does not touch it.
set CMAKE_OUTPUT_ARGS=-DCMAKE_ARCHIVE_OUTPUT_DIRECTORY_%CONFIG_UPPER%=%STAGE_FROM% -DCMAKE_COMPILE_PDB_OUTPUT_DIRECTORY_%CONFIG_UPPER%=%STAGE_FROM%

call "%ENGINE_ROOT%\Build\BatchFiles\RunUAT.bat" BuildCMakeLib -TargetLib=libWebSockets -TargetLibVersion=libwebsockets -TargetLibSourcePath="%SOURCE_DIR%" -TargetRootDir="%BUILD_ROOT%" -TargetPlatform=Win64 %UAT_ARCH_ARG% -TargetConfigs=%CONFIG_NAME% -LibOutputPath=lib -CMakeGenerator=VS2022 -CMakeAdditionalArguments="%CMAKE_ARGS% %CMAKE_OUTPUT_ARGS% %CMAKE_OPENSSL_ARGUMENTS%" -SkipCreateChangelist || exit /b 1
if not exist "%STAGE_FROM%\websockets_static.lib" (
	echo ERROR: %CONFIG_NAME% build produced no websockets_static.lib in %STAGE_FROM%
	exit /b 1
)
echo Staging %CONFIG_NAME% library to %STAGE_TO% ...
if not exist "%STAGE_TO%" mkdir "%STAGE_TO%"
rem The existing libraries are read-only when not checked out of Perforce, which
rem would make the copy fail; clear the attribute rather than require a checkout.
if exist "%STAGE_TO%\websockets_static.*" attrib -r "%STAGE_TO%\websockets_static.*"
copy /y "%STAGE_FROM%\websockets_static.lib" "%STAGE_TO%\" >nul || exit /b 1
if exist "%STAGE_FROM%\websockets_static.pdb" copy /y "%STAGE_FROM%\websockets_static.pdb" "%STAGE_TO%\" >nul
exit /b 0

:NoSource
echo ERROR: No CMakeLists.txt at "%LIBWEBSOCKETS_SRC%" - point this at an extracted libwebsockets 3.0.0 tree.
exit /b 1

:CopyFailed
echo ERROR: Failed to copy source from "%LIBWEBSOCKETS_SRC%" to "%SOURCE_DIR%".
exit /b 1

:OpenSSLPathHasSpaces
echo ERROR: the OpenSSL path contains spaces and no 8.3 short name is available:
echo   "%OPENSSL_INC%"
echo   "%OPENSSL_LIB%"
echo CMake arguments are passed on a single command line, so this would split.
echo Either use a workspace path without spaces, or enable 8.3 short names on
echo this volume ^(fsutil 8dot3name set^).
exit /b 1
