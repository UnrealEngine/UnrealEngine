@rem Copyright Epic Games, Inc. All Rights Reserved.
@rem Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
@echo off

set ENGINE_ROOT=%~dp0..\..\..\..\..\..
set SDK_ROOT=%~dp0..\..
call "%ENGINE_ROOT%\Build\BatchFiles\RunUAT.bat" BuildCMakeLib -TargetPlatform=Unix -TargetArchitecture=x86_64-unknown-linux-gnu -TargetLib=Pippen -TargetLibVersion=Sdk "-TargetRootDir=%SDK_ROOT%" -TargetConfigs=Release -LibOutputPath=lib -CMakeGenerator=Makefile -SkipCreateChangelist || exit /b
call "%ENGINE_ROOT%\Build\BatchFiles\RunUAT.bat" BuildCMakeLib -TargetPlatform=Unix -TargetArchitecture=aarch64-unknown-linux-gnueabi -TargetLib=Pippen -TargetLibVersion=Sdk "-TargetRootDir=%SDK_ROOT%" -TargetConfigs=Release -LibOutputPath=lib -CMakeGenerator=Makefile -SkipCreateChangelist || exit /b
