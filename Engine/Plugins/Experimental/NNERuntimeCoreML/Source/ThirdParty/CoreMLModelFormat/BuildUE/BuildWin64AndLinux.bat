@rem Copyright Epic Games, Inc. All Rights Reserved.
@echo off
setlocal EnableExtensions DisableDelayedExpansion

set SOURCE_ROOT=C:\MLModelParser
set PROTOC_PATH=%SOURCE_ROOT%\bin\Win64\x64\Release\protoc.exe
set "ENGINE_ROOT=%~dp0\..\..\..\..\..\..\.."
set "LIB_PATH=%~dp0\..\lib"
set "INCLUDE_PATH=%~dp0\..\include"
set "BIN_PATH=%~dp0\..\..\..\..\Binaries\ThirdParty\CoreMLModelFormat"

if exist "%SOURCE_ROOT%" rmdir /S /Q "%SOURCE_ROOT%" || exit /b 1
tar -xf "%~dp0\..\MLModelParser.zip"  -C C:\ || exit /b 1
git -C "%SOURCE_ROOT%" submodule update --init --recursive || exit /b 1

call "%ENGINE_ROOT%\Build\BatchFiles\RunUAT.bat" BuildCMakeLib ^
	-TargetPlatform=Win64 -TargetArchitecture=x64 -TargetConfigs=Release ^
	-TargetLib=MLModelParser -TargetLibVersion=. ^
	-TargetRootDir="%SOURCE_ROOT%"  -TargetLibSourcePath="%SOURCE_ROOT%" ^
	-LibOutputPath=lib -BinOutputPath=bin ^
	-CMakeGenerator=VS2022 ^
	-SkipCreateChangelist || exit /b

call "%ENGINE_ROOT%\Build\BatchFiles\RunUAT.bat" BuildCMakeLib ^
	-TargetPlatform=Win64 -TargetArchitecture=arm64 -TargetConfigs=Release ^
	-TargetLib=MLModelParser -TargetLibVersion=. ^
	-TargetRootDir="%SOURCE_ROOT%"  -TargetLibSourcePath="%SOURCE_ROOT%" ^
	-LibOutputPath=lib -BinOutputPath=bin ^
	-CMakeGenerator=VS2022 ^
	-CMakeAdditionalArguments="-DWITH_PROTOC=%PROTOC_PATH%" ^
	-SkipCreateChangelist || exit /b

call "%ENGINE_ROOT%\Build\BatchFiles\RunUAT.bat" BuildCMakeLib ^
	-TargetPlatform=Unix -TargetArchitecture=x86_64-unknown-linux-gnu -TargetConfigs=Release ^
	-TargetLib=MLModelParser -TargetLibVersion=. ^
	-TargetRootDir="%SOURCE_ROOT%"  -TargetLibSourcePath="%SOURCE_ROOT%" ^
	-BinOutputPath=bin ^
	-CMakeGenerator=NinjaBuild ^
	-CMakeAdditionalArguments="-DBUILD_WITH_LIBCXX=ON -Dprotobuf_BUILD_PROTOC_BINARIES=OFF -Dprotobuf_BUILD_LIBUPB=OFF -DCMAKE_CXX_SCAN_FOR_MODULES=OFF -DWITH_PROTOC=""%PROTOC_PATH%""" ^
	-SkipCreateChangelist || exit /b

call "%ENGINE_ROOT%\Build\BatchFiles\RunUAT.bat" BuildCMakeLib ^
	-TargetPlatform=Unix -TargetArchitecture=aarch64-unknown-linux-gnueabi -TargetConfigs=Release ^
	-TargetLib=MLModelParser -TargetLibVersion=. ^
	-TargetRootDir="%SOURCE_ROOT%"  -TargetLibSourcePath="%SOURCE_ROOT%" ^
	-BinOutputPath=bin ^
	-CMakeGenerator=NinjaBuild ^
	-CMakeAdditionalArguments="-DBUILD_WITH_LIBCXX=ON -Dprotobuf_BUILD_PROTOC_BINARIES=OFF -Dprotobuf_BUILD_LIBUPB=OFF -DCMAKE_CXX_SCAN_FOR_MODULES=OFF -DWITH_PROTOC=""%PROTOC_PATH%""" ^
	-SkipCreateChangelist|| exit /b

xcopy /I /V /F /Y "%SOURCE_ROOT%\Source\MLModelParser.h" "%INCLUDE_PATH%\" || exit /b 1

xcopy /I /V /F /Y "%SOURCE_ROOT%\lib\Win64\x64\Release\MLModelParser.lib" "%LIB_PATH%\Win64\x64\" || exit /b 1
xcopy /I /V /F /Y "%SOURCE_ROOT%\lib\Win64\arm64\Release\MLModelParser.lib" "%LIB_PATH%\Win64\arm64\" || exit /b 1

xcopy /I /V /F /Y "%SOURCE_ROOT%\bin\Win64\x64\Release\MLModelParser.dll" "%BIN_PATH%\Win64\x64\" || exit /b 1
xcopy /I /V /F /Y "%SOURCE_ROOT%\bin\Win64\arm64\Release\MLModelParser.dll" "%BIN_PATH%\Win64\arm64\" || exit /b 1

xcopy /I /V /F /Y "%SOURCE_ROOT%\bin\Unix\x86_64-unknown-linux-gnu\Release\libMLModelParser.so" "%BIN_PATH%\Unix\x86_64-unknown-linux-gnu\" || exit /b 1
xcopy /I /V /F /Y "%SOURCE_ROOT%\bin\Unix\aarch64-unknown-linux-gnueabi\Release\libMLModelParser.so" "%BIN_PATH%\Unix\aarch64-unknown-linux-gnueabi\" || exit /b 1

rmdir /S /Q "%SOURCE_ROOT%" || exit /b 1

pause
