// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options

#include "AutoRTFM.h"

#pragma clang optimize off
// CHECK: define dso_local void @NoOptimize
// CHECK: Z10NoOptimize
extern "C" void NoOptimize(char& X)
{
	AutoRTFM::Open([&]
	{
		X = 42;
	});
}
#pragma clang optimize on
