@rem Copyright Epic Games, Inc. All Rights Reserved.
@echo off
set ENGINE_ROOT=%~dp0..\..\..\..\..\..\..\..\..
set LIB_VERSION=protobuf-3.20.2
set LIB_SRC_ROOT=%ENGINE_ROOT%\Plugins\Experimental\NNERuntimeRDG\Source\ThirdParty\ProtobufEditor\%LIB_VERSION% 
set LIB_DST_ROOT=%ENGINE_ROOT%\Plugins\Experimental\NNERuntimeRDG\Source\ThirdParty\ProtobufEditor

set CMAKE_ARGUMENTS="-Dprotobuf_MSVC_STATIC_RUNTIME=OFF -Dprotobuf_BUILD_SHARED_LIBS=OFF -Dprotobuf_BUILD_TESTS=OFF -Dprotobuf_BUILD_EXAMPLES=OFF"

call "%ENGINE_ROOT%\Build\BatchFiles\RunUAT.bat" BuildCMakeLib ^
 	-TargetPlatform=Win64 ^
 	-TargetLib=libprotobuf-lite ^
 	-TargetLibVersion=%LIB_VERSION% ^
 	-TargetConfigs=Release ^
 	-LibOutputPath=lib ^
 	-TargetArchitecture=x64 ^
 	-CMakeGenerator=VS2019 ^
 	-SkipCreateChangelist ^
 	-TargetLibSourcePath="%LIB_SRC_ROOT%" ^
 	-TargetRootDir="%LIB_DST_ROOT%" ^
	-CMakeAdditionalArguments=%CMAKE_ARGUMENTS% ^
	-SkipCreateChangelist ^
 	|| exit /b

call "%ENGINE_ROOT%\Build\BatchFiles\RunUAT.bat" BuildCMakeLib ^
	-TargetPlatform=Win64 ^
	-TargetLib=libprotobuf-lite ^
	-TargetLibVersion=%LIB_VERSION% ^
	-TargetConfigs=Release ^
	-LibOutputPath=lib ^
	-TargetArchitecture=ARM64 ^
	-CMakeGenerator=VS2019 ^
	-SkipCreateChangelist ^
	-TargetLibSourcePath="%LIB_SRC_ROOT%" ^
	-TargetRootDir="%LIB_DST_ROOT%" ^
	-CMakeAdditionalArguments=%CMAKE_ARGUMENTS% ^
	-SkipCreateChangelist ^
	|| exit /b

