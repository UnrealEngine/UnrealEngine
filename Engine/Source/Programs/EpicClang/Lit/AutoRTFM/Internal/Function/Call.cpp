// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options

#include "AutoRTFM.h"

extern "C" void AnExternalFunction();

// The internal function itself still exists (external linkage).
// CHECK-LABEL: void @_Z8FunctionRc(
// CHECK:       call void @AnExternalFunction
// CHECK:       ret

// Internal functions have no trampoline.
// CHECK-NOT:   void @__RTFM._Z8FunctionRc(
[[clang::autortfm(autortfm_mode_internal)]] void Function(char& X)
{
	X = 42;
	AnExternalFunction();
}

// Function() is inlined into CallFunction() at O1.
// Internal mode means no instrumentation in either open or closed code.
// CHECK-LABEL: void @CallFunction(
// CHECK:       call void @AnExternalFunction
// CHECK:       ret

// CHECK-LABEL: void @__RTFM.CallFunction(
// CHECK:       call void @AnExternalFunction
// CHECK:       ret
extern "C" void CallFunction(char& X)
{
	Function(X);
}
