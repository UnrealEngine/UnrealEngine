// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options

#include "AutoRTFM.h"

extern "C" void* Touch(void*);

// CHECK: define dso_local void @__RTFM.Test
// CHECK: void @autortfm_record_write_4
// CHECK-NOT: void @autortfm_record_write_1
// The 4-byte write to `X` covers the 1-byte write to `X` later, so we check that we only do a single record write of 4-bytes.
extern "C" void Test(void* X)
{
	*(int*)X = 42;

	if (Touch(X))
	{
		*(char*)X += 42;	
	}
}
