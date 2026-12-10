// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -flto=thin -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O3 -flto=thin -o - %s | FileCheck %s %filecheck_options
// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /O2 /Fo%t_winO2.ll %s && FileCheck %s %filecheck_options --input-file=%t_winO2.ll

// A virtual call resolved by devirtualization to an open-mode override
// runs inside the trampoline emitted by
// EmitModeTrampolinesForAddressTakes for the override's vtable slot.
// When the optimizer inlines through the trampoline, the override's
// body lands inside a begin_mode(open) / end_mode(open) region; the
// closed clone of the caller must therefore not record the inlined
// store and must not rewire the inlined external call through the
// runtime lookup wrapper.

#include "AutoRTFM.h"

extern "C" void AnExternalFunction();

struct Base
{
	virtual void Foo(int* P) = 0;
};

struct Derived final : Base
{
	AUTORTFM_OPEN void Foo(int* P) final
	{
		*P = 42;
		AnExternalFunction();
	}
};

// CHECK-LABEL: void @__RTFM.Caller(
// CHECK-NOT:   autortfm_record_write
// CHECK-NOT:   __RTFM.$lookup
// CHECK:       ret void
extern "C" void Caller(int* P)
{
	Derived D;
	Base* B = &D;
	B->Foo(P);
}
