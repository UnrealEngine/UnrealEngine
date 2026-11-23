@ECHO OFF

REM Copyright Epic Games, Inc. All Rights Reserved.

REM UAT_ARGS, if set, is passed to RunUAT before the command (for example
REM "-NoCompile" when other script projects in the workspace do not build).

setlocal

REM The UE Android toolchain file reads the NDK location from ANDROID_NDK_ROOT.
if not defined NDKROOT goto NDKRootMissing
set ANDROID_NDK_ROOT=%NDKROOT%

set SCRIPT_DIR=%~dp0
set ENGINE_ROOT=%SCRIPT_DIR:\=/%../../../../../../
set TARGET_LIB=libstrophe
set TARGET_LIB_VERSION=libstrophe-0.9.3
set TARGET_PLATFORM=Android
set TARGET_CONFIGS=Release+Debug
set UE4_EXPAT_ROOT_DIR=%ENGINE_ROOT%/Source/ThirdParty/Expat/expat-2.2.10
set CMAKE_GENERATOR=Makefile
set MAKE_TARGET=

REM The Android builds have TLS disabled (DISABLE_TLS defaults to ON, so
REM tls_dummy.c is compiled) and do not link OpenSSL. They still get one build
REM per OpenSSL version, because tls_dummy.c defines tls_free, which OpenSSL 3's
REM libssl also exports; the source rename that avoids the clash only reaches a
REM platform once that platform's libraries are rebuilt. This version only names
REM the output subfolder, and must stay in step with TargetUsesOpenSSL3() in
REM OpenSSL.Build.cs.
set OPENSSL_VERSION=3.5.9
set CMAKE_ADDITIONAL_ARGUMENTS="-DEXPAT_PATH=%UE4_EXPAT_ROOT_DIR%/Lib"

REM BuildCMakeLib writes into <LibOutputPath>\Android\<Arch>\<Config>, which for
REM the default path is where the 1.1.1t libraries live. Build into a staging
REM folder instead and copy the results into the OpenSSL-<version> subfolder that
REM libstrophe.Build.cs reads through OpenSSL.GetDependentLibrarySubdirectory().
REM The staging folder is inside the engine, so each workspace has its own.
set STAGE_DIR=%~dp0..\..\..\..\..\..\Intermediate\ThirdPartySource\libstrophe-Android-stage

for %%A in (arm64 x64) do call :BuildArch %%A || exit /b 1
goto Exit

REM :BuildArch <AndroidArch>
:BuildArch
set TARGET_ARCHITECTURE=%~1
if exist "%STAGE_DIR%" rmdir /s /q "%STAGE_DIR%"
call "%ENGINE_ROOT%/Build/BatchFiles/RunUAT.bat" %UAT_ARGS% BuildCMakeLib -TargetLib=%TARGET_LIB% -TargetLibVersion=%TARGET_LIB_VERSION% -TargetPlatform=%TARGET_PLATFORM% -TargetArchitecture=%TARGET_ARCHITECTURE% -TargetConfigs=%TARGET_CONFIGS% -LibOutputPath="%STAGE_DIR%" -CMakeGenerator=%CMAKE_GENERATOR% -CMakeAdditionalArguments=%CMAKE_ADDITIONAL_ARGUMENTS% -MakeTarget=%MAKE_TARGET% -SkipCreateChangelist || exit /b 1
for %%C in (Debug Release) do (
	if not exist "%~dp0..\..\Lib\Android\%TARGET_ARCHITECTURE%\%%C\OpenSSL-%OPENSSL_VERSION%" mkdir "%~dp0..\..\Lib\Android\%TARGET_ARCHITECTURE%\%%C\OpenSSL-%OPENSSL_VERSION%"
	attrib -r "%~dp0..\..\Lib\Android\%TARGET_ARCHITECTURE%\%%C\OpenSSL-%OPENSSL_VERSION%\*" >nul 2>nul
	copy /y "%STAGE_DIR%\Android\%TARGET_ARCHITECTURE%\%%C\*.a" "%~dp0..\..\Lib\Android\%TARGET_ARCHITECTURE%\%%C\OpenSSL-%OPENSSL_VERSION%\" >nul || exit /b 1
)
rmdir /s /q "%STAGE_DIR%"
exit /b 0

:NDKRootMissing
echo Could not find Android NDK Root. Please check your NDKROOT environment variable and try again.
exit /b 1

:Exit
endlocal
