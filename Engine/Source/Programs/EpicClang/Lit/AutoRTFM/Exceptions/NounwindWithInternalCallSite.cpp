// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Tests that nounwind internal-mode functions with call-site markers
// compile without mode stack errors. When the function is nounwind,
// Clang still generates invokes for potentially-throwing calls (with
// terminate handlers). The optimizer may merge cleanup pads from
// different call-site markers since the function can never actually
// unwind. ConvertModeMarkers must handle this gracefully.

// RUN: clang-cl %windows_options /EHsc -fautortfm /c -Xclang -emit-llvm /O2 /Fo%t_win.ll %s
// RUN: FileCheck %s %filecheck_options --input-file=%t_win.ll

// RUN: clang++ -fautortfm %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options

#include "AutoRTFM.h"

// Internal-mode helper functions that the compiler may inline.
[[clang::autortfm(autortfm_mode_internal)]]
int InternalGetValue(int* p) { return *p; }

[[clang::autortfm(autortfm_mode_internal)]]
void InternalSetValue(int* p, int v) { *p = v; }

// Nounwind enabled-mode function that calls multiple internal functions.
// After inlining the internal functions, the call-site markers are
// sequential begin_mode(6)/end_mode(6) pairs. In a nounwind context,
// the optimizer may merge cleanup pads.
//
// CHECK-LABEL: define {{.*}}SwapValues
// The function should compile without mode stack errors.
extern "C" void SwapValues(int* a, int* b) noexcept
{
	int tmp = InternalGetValue(a);
	InternalSetValue(a, InternalGetValue(b));
	InternalSetValue(b, tmp);
}
