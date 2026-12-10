// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -flto=thin -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O3 -flto=thin -o - %s | FileCheck %s %filecheck_options
// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /O2 /Fo%t_winO2.ll %s && FileCheck %s %filecheck_options --input-file=%t_winO2.ll

// An internal-mode function called through a C-style function pointer
// reaches its body via the trampoline emitted for the &InternalImpl
// address-take. begin_mode(internal) / end_mode(internal) markers are
// stripped by ConvertModeMarkers, so the closed clone of the caller
// must not record the inlined store and must not rewire the inlined
// external call through the runtime lookup wrapper.

#include "AutoRTFM.h"

extern "C" void AnExternalFunction();

[[clang::autortfm(autortfm_mode_internal)]]
static void InternalImpl(int* P)
{
	*P = 42;
	AnExternalFunction();
}

using Fn = void (*)(int*);

// CHECK-LABEL: void @__RTFM.Caller(
// CHECK-NOT:   autortfm_record_write
// CHECK-NOT:   __RTFM.$lookup
// CHECK:       ret void
extern "C" void Caller(int* P)
{
	Fn F = &InternalImpl;
	F(P);
}
