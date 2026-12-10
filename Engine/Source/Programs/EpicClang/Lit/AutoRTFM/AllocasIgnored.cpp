// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options

#include "AutoRTFM.h"

extern "C" void SomeFunctionDeclaration(void*);

// CHECK: define dso_local void @__RTFM.IgnoreAllocaRecording
// CHECK: %[[X:[0-9a-zA-Z_.]+]] = alloca i8
// CHECK: store i8 42
extern "C" void IgnoreAllocaRecording()
{
	char X = 42;
	SomeFunctionDeclaration(&X);
}

// CHECK: define dso_local void @__RTFM.CannotIgnoreWithSelect
// CHECK: %[[X:[0-9a-zA-Z_.]+]] = alloca i8
// CHECK: store i8 42
// CHECK-NEXT: %[[cond:[0-9a-zA-Z_.]+]] = select i1
// CHECK-NEXT: void @autortfm_record_write
// CHECK-NEXT: store i8 13
extern "C" void CannotIgnoreWithSelect(char* P, bool C)
{
	char X = 42;
	*(C ? P : &X) = 13;
	SomeFunctionDeclaration(&X);
}

// CHECK: define dso_local void @__RTFM.CannotIgnoreWithPHI
// CHECK: void @autortfm_record_write
// CHECK-NEXT: store i8 13
extern "C" void CannotIgnoreWithPHI(char* P, bool C)
{
	char X = 42;

	if (C)
	{
		SomeFunctionDeclaration(P);
		P = &X;
	}

	*P = 13;
}
