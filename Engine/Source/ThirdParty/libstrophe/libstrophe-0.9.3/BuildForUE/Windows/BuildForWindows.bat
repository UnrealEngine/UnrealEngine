@ECHO OFF

REM Copyright Epic Games, Inc. All Rights Reserved.

setlocal

rem SET UE4_OPENSSL_ROOT_DIR="D:/YOUR_UE4_WORKSPACE_HERE/Engine/Source/ThirdParty/OpenSSL/1.1.1c"
rem SET UE4_EXPAT_ROOT_DIR="D:/YOUR_UE4_WORKSPACE_HERE/Engine/Source/ThirdParty/Expat/expat-2.2.10"

REM This should match to keep everyone sane!
SET UE_TOOLSET_IDE=VS2015

REM OpenSSL headers, resolved per architecture. These are include paths only -
REM strophe is a static library and links no OpenSSL code - but they decide which
REM API the TLS backend is compiled against, so they have to match what
REM OpenSSL.Build.cs selects for each architecture.
REM
REM The two architectures can be on different OpenSSL versions, so each has its
REM own root and both fall back to the shared UE4_OPENSSL_ROOT_DIR that
REM BuildWindowsPlatforms.bat sets. Do not simply point UE4_OPENSSL_ROOT_DIR at a
REM newer OpenSSL: the Android and Unix builds in that same script read it too.
if not defined UE4_OPENSSL_WIN64_ROOT_DIR set UE4_OPENSSL_WIN64_ROOT_DIR=%UE4_OPENSSL_ROOT_DIR%
if not defined UE4_OPENSSL_ARM64_ROOT_DIR set UE4_OPENSSL_ARM64_ROOT_DIR=%UE4_OPENSSL_ROOT_DIR%

REM 1.1.1t keeps its Windows headers under a "VS2015" folder; 3.x drops it. Probe
REM rather than hardcode, so this works whichever version each root points at.
SET OPENSSL_INCLUDE_X64=%UE4_OPENSSL_WIN64_ROOT_DIR%/include/Win64
if exist "%UE4_OPENSSL_WIN64_ROOT_DIR%\include\Win64\%UE_TOOLSET_IDE%\openssl" SET OPENSSL_INCLUDE_X64=%UE4_OPENSSL_WIN64_ROOT_DIR%/include/Win64/%UE_TOOLSET_IDE%
SET OPENSSL_INCLUDE_ARM64=%UE4_OPENSSL_ARM64_ROOT_DIR%/include/WinArm64
if exist "%UE4_OPENSSL_ARM64_ROOT_DIR%\include\WinArm64\%UE_TOOLSET_IDE%\openssl" SET OPENSSL_INCLUDE_ARM64=%UE4_OPENSSL_ARM64_ROOT_DIR%/include/WinArm64/%UE_TOOLSET_IDE%

if not exist "%OPENSSL_INCLUDE_X64%/openssl/ssl.h" goto :OpenSSLIncludeMissingX64
if not exist "%OPENSSL_INCLUDE_ARM64%/openssl/ssl.h" goto :OpenSSLIncludeMissingArm64

set PATH_TO_CMAKE_FILE=%CD%\..\

REM Temporary build directories (used as working directories when running CMake)
REM (UE4 needs VS2015 folder, even for VS2017/VS2019 builds)
set VS2015_X64_PATH="%PATH_TO_CMAKE_FILE%..\Win64\%UE_TOOLSET_IDE%\Build"
set WIN64_LIB_PATH="%PATH_TO_CMAKE_FILE%\..\Lib\Win64\%UE_TOOLSET_IDE%"
set ARM64_LIB_PATH="%PATH_TO_CMAKE_FILE%\..\Lib\WinArm64"

REM UE4 third-party folder paths
if not exist "%UE4_OPENSSL_ROOT_DIR%" goto OpenSSLMissing
if not exist "%UE4_EXPAT_ROOT_DIR%" goto ExpatMissing

REM MSBuild Directory
for /f "delims=" %%V in ('"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -property installationPath') do SET _vsinstall=%%V
if errorlevel 1 goto VStudioMissing
SET _msbuild=%_vsinstall%\MSBuild\Current\Bin\
if not exist "%_msbuild%msbuild.exe" goto MSBuildMissing

REM Build for VS2017 (64-bit)
echo Generating libstrophe solution for VS2017 (64-bit)...
if exist "%VS2015_X64_PATH%" (rmdir "%VS2015_X64_PATH%" /s/q)
mkdir "%VS2015_X64_PATH%"
cd "%VS2015_X64_PATH%"
"%_vsinstall%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe" -G "Visual Studio 17 2022" -A x64 -DCMAKE_SUPPRESS_REGENERATION=1 -DSOCKET_IMPL=../../../src/sock.c -DOPENSSL_PATH="%OPENSSL_INCLUDE_X64%" -DDISABLE_TLS=0 -DEXPAT_PATH="%UE4_EXPAT_ROOT_DIR%/lib" %PATH_TO_CMAKE_FILE%
echo Building libstrophe solution for VS2017 (64-bit, Debug)...
"%_msbuild%msbuild.exe" libstrophe.sln /t:build /p:Configuration=Debug
echo Building libstrophe solution for VS2017 (64-bit, Release)...
"%_msbuild%msbuild.exe" libstrophe.sln /t:build /p:Configuration=Release
cd "%PATH_TO_CMAKE_FILE%"
REM libstrophe's TLS backend is compiled against OpenSSL's headers, so a build is
REM only valid for the OpenSSL version it was built with. Keep one per version so
REM switching version in OpenSSL.Build.cs does not require rebuilding this library.
REM The folder name is taken from the leaf of UE4_OPENSSL_WIN64_ROOT_DIR - the
REM root the x64 headers above come from - rather than hardcoded, so it always
REM matches what was actually compiled against; libstrophe.Build.cs reads the
REM same name from OpenSSL.GetDependentLibrarySubdirectory(). That function only
REM gives 3.x a subfolder, so a 1.x build gets an empty variant and is staged in
REM the flat folder, where 1.1.1t has always lived.
for %%I in ("%UE4_OPENSSL_WIN64_ROOT_DIR%") do set OPENSSL_X64_VERSION=%%~nxI
set OPENSSL_X64_VARIANT=OpenSSL-%OPENSSL_X64_VERSION%
if "%OPENSSL_X64_VERSION:~0,2%"=="1." set OPENSSL_X64_VARIANT=
if not exist %WIN64_LIB_PATH%\Debug\%OPENSSL_X64_VARIANT% mkdir %WIN64_LIB_PATH%\Debug\%OPENSSL_X64_VARIANT%
if not exist %WIN64_LIB_PATH%\Release\%OPENSSL_X64_VARIANT% mkdir %WIN64_LIB_PATH%\Release\%OPENSSL_X64_VARIANT%
REM Synced files are read-only, so clear the flag or move cannot replace them.
attrib -r %WIN64_LIB_PATH%\Debug\%OPENSSL_X64_VARIANT%\strophe.* 2>nul
attrib -r %WIN64_LIB_PATH%\Release\%OPENSSL_X64_VARIANT%\strophe.* 2>nul
move /y %VS2015_X64_PATH%\Debug\strophe.lib %WIN64_LIB_PATH%\Debug\%OPENSSL_X64_VARIANT% || exit /b 1
move /y %VS2015_X64_PATH%\Debug\strophe.pdb %WIN64_LIB_PATH%\Debug\%OPENSSL_X64_VARIANT% || exit /b 1
move /y %VS2015_X64_PATH%\Release\strophe.lib %WIN64_LIB_PATH%\Release\%OPENSSL_X64_VARIANT% || exit /b 1
echo rmdir "%VS2015_X64_PATH%" /s/q
cd ..

if exist "%VS2015_X64_PATH%" (rmdir "%VS2015_X64_PATH%" /s/q)
mkdir "%VS2015_X64_PATH%"
cd "%VS2015_X64_PATH%"
"%_vsinstall%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe" -G "Visual Studio 17 2022" -A arm64 -DCMAKE_SUPPRESS_REGENERATION=1 -DSOCKET_IMPL=../../../src/sock.c -DOPENSSL_PATH="%OPENSSL_INCLUDE_ARM64%" -DDISABLE_TLS=0 -DEXPAT_PATH="%UE4_EXPAT_ROOT_DIR%/lib" %PATH_TO_CMAKE_FILE%
echo Building libstrophe solution for VS2017 (64-bit arm, Debug)...
"%_msbuild%msbuild.exe" libstrophe.sln /t:build /p:Configuration=Debug
echo Building libstrophe solution for VS2017 (64-bit arm, Release)...
"%_msbuild%msbuild.exe" libstrophe.sln /t:build /p:Configuration=Release
cd "%PATH_TO_CMAKE_FILE%"
REM Same per-version staging as x64 above, named from UE4_OPENSSL_ARM64_ROOT_DIR.
for %%I in ("%UE4_OPENSSL_ARM64_ROOT_DIR%") do set OPENSSL_ARM64_VERSION=%%~nxI
set OPENSSL_ARM64_VARIANT=OpenSSL-%OPENSSL_ARM64_VERSION%
if "%OPENSSL_ARM64_VERSION:~0,2%"=="1." set OPENSSL_ARM64_VARIANT=
if not exist %ARM64_LIB_PATH%\Debug\%OPENSSL_ARM64_VARIANT% mkdir %ARM64_LIB_PATH%\Debug\%OPENSSL_ARM64_VARIANT%
if not exist %ARM64_LIB_PATH%\Release\%OPENSSL_ARM64_VARIANT% mkdir %ARM64_LIB_PATH%\Release\%OPENSSL_ARM64_VARIANT%
attrib -r %ARM64_LIB_PATH%\Debug\%OPENSSL_ARM64_VARIANT%\strophe.* 2>nul
attrib -r %ARM64_LIB_PATH%\Release\%OPENSSL_ARM64_VARIANT%\strophe.* 2>nul
move /y %VS2015_X64_PATH%\Debug\strophe.lib %ARM64_LIB_PATH%\Debug\%OPENSSL_ARM64_VARIANT% || exit /b 1
move /y %VS2015_X64_PATH%\Debug\strophe.pdb %ARM64_LIB_PATH%\Debug\%OPENSSL_ARM64_VARIANT% || exit /b 1
move /y %VS2015_X64_PATH%\Release\strophe.lib %ARM64_LIB_PATH%\Release\%OPENSSL_ARM64_VARIANT% || exit /b 1
echo rmdir "%VS2015_X64_PATH%" /s/q
cd ..

goto Exit

:MSBuildMissing
echo MSBuild not found. Please check your Visual Studio install and try again.
goto Exit

:OpenSSLMissing
echo Could not find UE4 Openssl. Please check your UE4_OPENSSL_ROOT_DIR environment variable and try again.
goto Exit

:ExpatMissing
echo Could not find UE4 Expat. Please check your UE4_EXPAT_ROOT_DIR environment variable and try again.
goto Exit

:OpenSSLIncludeMissingX64
echo Could not find OpenSSL headers for x64 at "%OPENSSL_INCLUDE_X64%".
echo Set UE4_OPENSSL_WIN64_ROOT_DIR to the OpenSSL version that OpenSSL.Build.cs
echo selects for Win64, or fix UE4_OPENSSL_ROOT_DIR.
goto Exit

:OpenSSLIncludeMissingArm64
echo Could not find OpenSSL headers for Arm64 at "%OPENSSL_INCLUDE_ARM64%".
echo Set UE4_OPENSSL_ARM64_ROOT_DIR to the OpenSSL version that OpenSSL.Build.cs
echo selects for WinArm64, or fix UE4_OPENSSL_ROOT_DIR.
goto Exit

:Exit
endlocal
