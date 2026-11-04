@rem Copyright Epic Games, Inc. All Rights Reserved.
@echo off

rem Cross-compiles the OpenAPV static library for Linux x86_64 and arm64 on Windows with the UE toolchain, then copies
rem it to Deploy\Unix\<arch>\lib\oapv\ (open those files for edit first).
rem Usage: BuildForLinux.bat <version folder>, with the OpenAPV source in Engine\Source\ThirdParty\OpenAPV\<version folder>.
rem LINUX_MULTIARCH_ROOT must point to the toolchain named by MainVersion in Engine\Config\Linux\Linux_SDK.json.
rem BuildCMakeLib needs a P4 connection; if UAT can't find the workspace, set uebp_PORT, uebp_USER and uebp_CLIENT.

setlocal
set OAPV_VERSION=%~1
if "%OAPV_VERSION%"=="" (
	echo Usage: BuildForLinux.bat ^<version folder^>
	exit /b 1
)
if "%LINUX_MULTIARCH_ROOT%"=="" (
	echo LINUX_MULTIARCH_ROOT is not set.
	exit /b 1
)
set OAPV_ROOT=%~dp0..
set LIB_ROOT=%OAPV_ROOT%\%OAPV_VERSION%
if not exist "%LIB_ROOT%\CMakeLists.txt" (
	echo No OpenAPV source in %LIB_ROOT%.
	exit /b 1
)
set ENGINE_ROOT=%OAPV_ROOT%\..\..\..
set PROJECT_INCLUDE=%~dp0OpenAPVProjectInclude.cmake
set CMAKE_ADDITIONAL_ARGUMENTS=-DOAPV_BUILD_SHARED_LIB=OFF -DOAPV_BUILD_APPS=OFF -DENABLE_TESTS=OFF -DCMAKE_PROJECT_INCLUDE=%PROJECT_INCLUDE:\=/%

for %%A in (x86_64-unknown-linux-gnu aarch64-unknown-linux-gnueabi) do (
	call "%ENGINE_ROOT%\Build\BatchFiles\RunUAT.bat" BuildCMakeLib -TargetPlatform=Unix -TargetArchitecture=%%A -TargetLib=OpenAPV -TargetLibVersion=%OAPV_VERSION% -TargetConfigs=Release -LibOutputPath=lib -CMakeGenerator=Makefile -MakeTarget=oapv -CMakeAdditionalArguments="%CMAKE_ADDITIONAL_ARGUMENTS%" -SkipCreateChangelist || exit /b 1
	if not exist "%OAPV_ROOT%\Deploy\Unix\%%A\lib\oapv" mkdir "%OAPV_ROOT%\Deploy\Unix\%%A\lib\oapv"
	copy /y "%LIB_ROOT%\lib\Unix\%%A\Release\liboapv.a" "%OAPV_ROOT%\Deploy\Unix\%%A\lib\oapv\liboapv.a" || exit /b 1
)

rem The build output isn't part of the depot.
rmdir /s /q "%LIB_ROOT%\lib" "%LIB_ROOT%\Binaries" "%LIB_ROOT%\Intermediate" 2>nul
echo Linux libraries copied to %OAPV_ROOT%\Deploy\Unix.
exit /b 0
