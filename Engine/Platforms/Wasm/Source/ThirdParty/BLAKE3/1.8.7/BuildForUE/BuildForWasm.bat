@rem Copyright Epic Games, Inc. All Rights Reserved.
@echo off

set ENGINE_ROOT=%~dp0..\..\..\..\..\..\..
rem call "%ENGINE_ROOT%\Build\BatchFiles\RunUAT.bat" BuildCMakeLib -TargetPlatform=Wasm -TargetArchitecture=Wasm32 -TargetLib=BLAKE3 -TargetLibVersion=1.8.7 -TargetConfigs=Release -LibOutputPath=lib -CMakeGenerator=Makefile -CMakeAdditionalArguments="-DBLAKE3_NO_SSE2=ON -DBLAKE3_NO_AVX2=ON -DBLAKE3_NO_AVX512=ON" -SkipCreateChangelist
call "%ENGINE_ROOT%\Build\BatchFiles\RunUAT.bat" BuildCMakeLib -TargetPlatform=Wasm -TargetArchitecture=Wasm64 -TargetLib=BLAKE3 -TargetLibVersion=1.8.7 -TargetConfigs=Release -LibOutputPath=lib -CMakeGenerator=Makefile -CMakeAdditionalArguments="-DBLAKE3_NO_SSE2=ON -DBLAKE3_NO_AVX2=ON -DBLAKE3_NO_AVX512=ON" -SkipCreateChangelist
