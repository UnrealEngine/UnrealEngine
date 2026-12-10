#!/bin/zsh -e
# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#
# iOS builds ONLY the ship-side pippen_apply static library (there is no
# patch authoring on device). Device (arm64) plus simulator (arm64 -- UBT's
# UnrealArch.IOSSimulator is arm64-only, there is no x86_64 simulator target).
# The simulator archive is kept in its own variant directory (lib/IOS/
# iossimulator) rather than lipo'd because the device and simulator arm64
# slices would collide in a universal binary.

SDK_ROOT=${0:a:h:h:h}
ENGINE_ROOT=${0:a:h:h:h:h:h:h:h}

# Device (arm64 -- picks the iphoneos SDK)
"${ENGINE_ROOT}/Build/BatchFiles/RunUAT.command" BuildCMakeLib -TargetPlatform=IOS -TargetArchitecture=arm64 -TargetLib=Pippen -TargetLibVersion=Sdk "-TargetRootDir=${SDK_ROOT}" -TargetConfigs=Release -LibOutputPath=lib -CMakeGenerator=Makefile -CMakeAdditionalArguments="-DCMAKE_OSX_DEPLOYMENT_TARGET=16.0" -SkipCreateChangelist

# Simulator (iossimulator -- arm64 against the iphonesimulator SDK)
"${ENGINE_ROOT}/Build/BatchFiles/RunUAT.command" BuildCMakeLib -TargetPlatform=IOS -TargetArchitecture=iossimulator -TargetLib=Pippen -TargetLibVersion=Sdk "-TargetRootDir=${SDK_ROOT}" -TargetConfigs=Release -LibOutputPath=lib -CMakeGenerator=Makefile -CMakeAdditionalArguments="-DCMAKE_OSX_DEPLOYMENT_TARGET=16.0" -SkipCreateChangelist
