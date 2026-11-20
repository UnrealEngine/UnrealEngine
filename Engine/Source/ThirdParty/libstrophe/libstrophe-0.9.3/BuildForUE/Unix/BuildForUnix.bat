@ECHO OFF

REM Copyright Epic Games, Inc. All Rights Reserved.

REM Optional first argument limits which architecture is built: "x64", "arm64",
REM or omitted for both. UAT_ARGS, if set, is passed to RunUAT before the command
REM (for example "-NoCompile" when other script projects in the workspace do not build).

setlocal

set ENGINE_ROOT=%CD:\=/%/../../../../../../
set TARGET_LIB=libstrophe
set TARGET_LIB_VERSION=libstrophe-0.9.3
set TARGET_PLATFORM=Unix
set TARGET_CONFIGS=Release+Debug
set LIB_OUTPUT_PATH=Lib
set UE4_EXPAT_ROOT_DIR=%ENGINE_ROOT%/Source/ThirdParty/Expat/expat-2.2.10
set CMAKE_GENERATOR=Makefile
set MAKE_TARGET=

set TARGET_ARCH=%~1
if not defined TARGET_ARCH set TARGET_ARCH=all

REM The Unix builds have TLS disabled (DISABLE_TLS defaults to ON, so tls_dummy.c
REM is compiled) and do not link OpenSSL. They still get one build per OpenSSL
REM version, because tls_dummy.c defines tls_free, which OpenSSL 3's libssl also
REM exports; the source rename that avoids the clash only reaches a platform once
REM that platform's libraries are rebuilt. These versions must stay in step with
REM TargetUsesOpenSSL3() in OpenSSL.Build.cs.
set OPENSSL_VERSION_X64=3.5.9
set OPENSSL_VERSION_ARM64=3.5.9

set STAGE_DIR=%TEMP%\libstrophe-unix-stage

if /i "%TARGET_ARCH%"=="arm64" goto :Arm64

REM BuildCMakeLib writes into <LibOutputPath>\Unix\<Arch>\<Config>, which for the
REM default path is where the 1.1.1t libraries live. Build into a staging folder
REM instead and copy the results into the OpenSSL-<version> subfolder that
REM libstrophe.Build.cs reads through OpenSSL.GetDependentLibrarySubdirectory().
set TARGET_ARCHITECTURE=x86_64-unknown-linux-gnu
if exist "%STAGE_DIR%" rmdir /s /q "%STAGE_DIR%"
set CMAKE_ADDITIONAL_ARGUMENTS="-DBUILD_PIC_LIBRARY:BOOL=ON -DEXPAT_PATH=%UE4_EXPAT_ROOT_DIR%/Lib -DOPENSSL_PATH=%ENGINE_ROOT%/Source/ThirdParty/OpenSSL/%OPENSSL_VERSION_X64%/include/Unix"
call "%ENGINE_ROOT%/Build/BatchFiles/RunUAT.bat" %UAT_ARGS% BuildCMakeLib -TargetLib=%TARGET_LIB% -TargetLibVersion=%TARGET_LIB_VERSION% -TargetPlatform=%TARGET_PLATFORM% -TargetArchitecture=%TARGET_ARCHITECTURE% -TargetConfigs=%TARGET_CONFIGS% -LibOutputPath=%STAGE_DIR% -CMakeGenerator=%CMAKE_GENERATOR% -CMakeAdditionalArguments=%CMAKE_ADDITIONAL_ARGUMENTS% -MakeTarget=%MAKE_TARGET% -SkipCreateChangelist || exit /b
for %%C in (Debug Release) do (
	if not exist "%~dp0..\..\Lib\Unix\%TARGET_ARCHITECTURE%\%%C\OpenSSL-%OPENSSL_VERSION_X64%" mkdir "%~dp0..\..\Lib\Unix\%TARGET_ARCHITECTURE%\%%C\OpenSSL-%OPENSSL_VERSION_X64%"
	attrib -r "%~dp0..\..\Lib\Unix\%TARGET_ARCHITECTURE%\%%C\OpenSSL-%OPENSSL_VERSION_X64%\*" >nul 2>nul
	copy /y "%STAGE_DIR%\Unix\%TARGET_ARCHITECTURE%\%%C\*.a" "%~dp0..\..\Lib\Unix\%TARGET_ARCHITECTURE%\%%C\OpenSSL-%OPENSSL_VERSION_X64%\" >nul || exit /b 1
)
rmdir /s /q "%STAGE_DIR%"

:Arm64
if /i "%TARGET_ARCH%"=="x64" goto Exit

set TARGET_ARCHITECTURE=aarch64-unknown-linux-gnueabi
if exist "%STAGE_DIR%" rmdir /s /q "%STAGE_DIR%"
set CMAKE_ADDITIONAL_ARGUMENTS="-DBUILD_PIC_LIBRARY:BOOL=ON -DEXPAT_PATH=%UE4_EXPAT_ROOT_DIR%/Lib -DOPENSSL_PATH=%ENGINE_ROOT%/Source/ThirdParty/OpenSSL/%OPENSSL_VERSION_ARM64%/include/Unix"
call "%ENGINE_ROOT%/Build/BatchFiles/RunUAT.bat" %UAT_ARGS% BuildCMakeLib -TargetLib=%TARGET_LIB% -TargetLibVersion=%TARGET_LIB_VERSION% -TargetPlatform=%TARGET_PLATFORM% -TargetArchitecture=%TARGET_ARCHITECTURE% -TargetConfigs=%TARGET_CONFIGS% -LibOutputPath=%STAGE_DIR% -CMakeGenerator=%CMAKE_GENERATOR% -CMakeAdditionalArguments=%CMAKE_ADDITIONAL_ARGUMENTS% -MakeTarget=%MAKE_TARGET% -SkipCreateChangelist || exit /b
for %%C in (Debug Release) do (
	if not exist "%~dp0..\..\Lib\Unix\%TARGET_ARCHITECTURE%\%%C\OpenSSL-%OPENSSL_VERSION_ARM64%" mkdir "%~dp0..\..\Lib\Unix\%TARGET_ARCHITECTURE%\%%C\OpenSSL-%OPENSSL_VERSION_ARM64%"
	attrib -r "%~dp0..\..\Lib\Unix\%TARGET_ARCHITECTURE%\%%C\OpenSSL-%OPENSSL_VERSION_ARM64%\*" >nul 2>nul
	copy /y "%STAGE_DIR%\Unix\%TARGET_ARCHITECTURE%\%%C\*.a" "%~dp0..\..\Lib\Unix\%TARGET_ARCHITECTURE%\%%C\OpenSSL-%OPENSSL_VERSION_ARM64%\" >nul || exit /b 1
)
rmdir /s /q "%STAGE_DIR%"

goto Exit

:Exit
endlocal
