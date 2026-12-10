// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options

#include "AutoRTFM.h"

static void __attribute__((always_inline)) StaticOpenFoldsAway(char& X)
{
	AutoRTFM::Open([&]
	{
		X = 29;
	});

	AutoRTFM::Open([&]
	{
		X += 13;
	});
}

// CHECK: define dso_local void @NestedOpenFoldsAway
// CHECK: store i8 42
// CHECK-NEXT: ret void
extern "C" void NestedOpenFoldsAway(char& X)
{
	AutoRTFM::Open([&]
	{
		StaticOpenFoldsAway(X);
	});
}
