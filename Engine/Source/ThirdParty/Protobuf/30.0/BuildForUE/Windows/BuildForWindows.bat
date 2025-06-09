@rem Copyright Epic Games, Inc. All Rights Reserved.
@echo off
 
set LIB_ROOT=%~dp0..\..
set ENGINE_ROOT=%~dp0..\..\..\..\..\..
set THIRDPARTY_ROOT=%ENGINE_ROOT%\Source\ThirdParty
set CMAKE_ADDITIONAL_ARGUMENTS=-DCMAKE_CXX_STANDARD=20 -DCMAKE_INSTALL_PREFIX=%LIB_ROOT% -DCMAKE_INSTALL_LIBDIR=lib\Win64\x64\Release -DCMAKE_INSTALL_BINDIR=bin\Win64\x64\Release -DBUILD_SHARED_LIBS=OFF -Dprotobuf_BUILD_TESTS=OFF -DCMAKE_FIND_USE_SYSTEM_ENVIRONMENT_PATH=OFF -Dprotobuf_MSVC_STATIC_RUNTIME=OFF -Dprotobuf_BUILD_PROTOBUF_BINARIES=ON -Dprotobuf_BUILD_PROTOC_BINARIES=OFF -Dprotobuf_BUILD_LIBUPB=OFF
set CMAKE_ABSL_ARGUMENTS=-Dprotobuf_ABSL_PROVIDER=package -Dabsl_DIR=%THIRDPARTY_ROOT%\abseil\20240722.0\lib\Win64\x64\Release\cmake\absl
set CMAKE_ZLIB_ARGUMENTS=-DZLIB_ROOT=%THIRDPARTY_ROOT%\zlib\1.2.12\lib\Win64\Release -DZLIB_INCLUDE_DIR=%THIRDPARTY_ROOT%\zlib\1.2.12\include
call "%ENGINE_ROOT%\Build\BatchFiles\RunUAT.bat" BuildCMakeLib -TargetPlatform=Win64 -TargetArchitecture=x64 -TargetLib=Protobuf -TargetLibVersion=30.0 -TargetLibSourcePath=%LIB_ROOT%\src -TargetConfigs=Release -LibOutputPath=lib -BinOutputPath=bin -IncludeOutputPath=include -CMakeGenerator=VS2022 -CMakeAdditionalArguments="%CMAKE_ADDITIONAL_ARGUMENTS% %CMAKE_ABSL_ARGUMENTS% %CMAKE_ZLIB_ARGUMENTS% %CMAKE_ABSL_ARGUMENTS%" -SkipCreateChangelist -MakeTarget=INSTALL -SkipCleanup || exit /b