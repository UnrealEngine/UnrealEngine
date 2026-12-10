// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -flto=thin -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O3 -flto=thin -o - %s | FileCheck %s %filecheck_options
// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /O2 /Fo%t_winO2.ll %s && FileCheck %s %filecheck_options --input-file=%t_winO2.ll

// A captureless lambda annotated AUTORTFM_OPEN decays to a function
// pointer through its static invoker. The +[] form is an address-take
// of the invoker; SemaLambda propagates the open mode to it, so the
// trampoline emitted for that address-take brackets the lambda body
// with begin_mode(open) / end_mode(open). The closed clone of the
// caller must not record the inlined store and must not rewire the
// inlined external call through the runtime lookup wrapper.

#include "AutoRTFM.h"

extern "C" void AnExternalFunction();

using Fn = void (*)(int*);

// CHECK-LABEL: void @__RTFM.Caller(
// CHECK-NOT:   autortfm_record_write
// CHECK-NOT:   __RTFM.$lookup
// CHECK:       ret void
extern "C" void Caller(int* P)
{
	Fn F = +[] AUTORTFM_OPEN (int* P)
	{
		*P = 42;
		AnExternalFunction();
	};
	F(P);
}
