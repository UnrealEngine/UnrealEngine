// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options

#include "AutoRTFM.h"

extern "C" void* Touch(void*);

// CHECK: define dso_local void @__RTFM.Test
// CHECK: void @autortfm_record_write_1
// CHECK: void @autortfm_record_write_4
// The 1-byte write to `X` does not cover the 4-byte write later, and since they don't share a post domination relationship we cannot
// use a 4-byte record earlier either (so both records have to be present).
extern "C" void Test(void* X)
{
	*(char*)X = 42;

	if (Touch(X))
	{
		*(int*)X += 42;	
	}
}
