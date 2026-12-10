// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Tests that open functions called via invoke (when exceptions are enabled)
// get correct mode markers. EmitModeMarkers must handle InvokeInst in
// addition to CallInst, so the closed clone has maybe_throw() at the
// open/closed boundary.
//
// This test does NOT pass -fno-exceptions, so calls to non-noexcept functions
// are lowered as InvokeInst rather than CallInst.

// RUN: clang++ -fautortfm %linux_x64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm %linux_aarch64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options
// RUN: clang-cl %windows_options /EHsc -fautortfm /c -Xclang -emit-llvm /O1 /Fo%t_winO1.ll %s && FileCheck %s %filecheck_options --input-file=%t_winO1.ll

#include "AutoRTFM.h"

extern "C" void AnExternalFunction();

// Open noinline function. NOT marked noexcept, so with exceptions enabled
// calls to it are lowered as InvokeInst (not CallInst).
extern "C" AUTORTFM_OPEN [[clang::noinline]] void OpenMayThrow()
{
	AnExternalFunction();
}

// The closed clone must have maybe_throw() after the call/invoke to
// OpenMayThrow.
//
// CHECK-LABEL: void @__RTFM.Caller()
// CHECK-NOT:   autortfm_record_write
// CHECK:       OpenMayThrow
// CHECK:       call void @autortfm_maybe_throw()
// CHECK:       ret
extern "C" void Caller()
{
	OpenMayThrow();
}
