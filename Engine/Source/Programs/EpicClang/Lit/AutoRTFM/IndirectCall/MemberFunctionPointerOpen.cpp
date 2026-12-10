// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -flto=thin -o - %s | FileCheck %s %filecheck_options

// A non-virtual open-mode method called through a pointer-to-member-
// function reaches its body via the trampoline emitted for the
// &Obj::OpenMethod address-take. The trampoline brackets the inlined
// body with begin_mode(open) / end_mode(open); the closed clone of
// the caller must not record the inlined store and must not rewire
// the inlined external call through the runtime lookup wrapper.

#include "AutoRTFM.h"

extern "C" void AnExternalFunction();

struct Obj
{
	AUTORTFM_OPEN void OpenMethod(int* P)
	{
		*P = 42;
		AnExternalFunction();
	}
};

using Pmf = void (Obj::*)(int*);

// CHECK-LABEL: void @__RTFM.Caller(
// CHECK-NOT:   autortfm_record_write
// CHECK-NOT:   __RTFM.$lookup
// CHECK:       ret void
extern "C" void Caller(int* P)
{
	Obj O;
	Pmf M = &Obj::OpenMethod;
	(O.*M)(P);
}
