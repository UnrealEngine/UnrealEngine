// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options

#include "AutoRTFM.h"

extern "C" void SomeFunctionDeclaration(void*);

// CHECK: @__RTFM.IgnoreOperatorNewRecording
// CHECK-NOT: void @autortfm_record_write
// CHECK: store i32 42
extern "C" int* IgnoreOperatorNewRecording()
{
	return new int(42);
}

// CHECK: define dso_local void @__RTFM.CannotIgnoreWithSelect
// CHECK: store i32 42
// CHECK: %[[cond:[0-9a-zA-Z_.]+]] = select i1
// CHECK: void @autortfm_record_write
// CHECK-NEXT: store i32 13
extern "C" void CannotIgnoreWithSelect(int* P, bool C)
{
	int* X = new int(42);
	*(C ? P : X) = 13;
	SomeFunctionDeclaration(X);
}

// CHECK: define dso_local void @__RTFM.CannotIgnoreWithPHI
// CHECK: void @autortfm_record_write
// CHECK-NEXT: store i32 13
extern "C" void CannotIgnoreWithPHI(int* P, bool C)
{
	if (C)
	{
		SomeFunctionDeclaration(P);
		P = new int(42);
	}

	*P = 13;
}
