// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -flto=thin -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O3 -flto=thin -o - %s | FileCheck %s %filecheck_options
// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /O2 /Fo%t_winO2.ll %s && FileCheck %s %filecheck_options --input-file=%t_winO2.ll

// A virtual call resolved to an internal-mode override executes
// natively in closed context (internal markers are stripped, not
// converted to maybe_throw). The trampoline brackets the inlined
// body with begin_mode(internal) / end_mode(internal); the closed
// clone of the caller must not record the inlined store and must
// not rewire the inlined external call through the runtime lookup
// wrapper.

#include "AutoRTFM.h"

extern "C" void AnExternalFunction();

struct Base
{
	virtual void Foo(int* P) = 0;
};

struct Derived final : Base
{
	[[clang::autortfm(autortfm_mode_internal)]]
	void Foo(int* P) final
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
