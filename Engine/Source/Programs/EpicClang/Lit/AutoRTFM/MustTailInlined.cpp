// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Tests that musttail inside a forceinline function works correctly when the
// forceinline function is inlined into an internal caller. The musttail decays
// to a regular call after inlining, and the mode markers must still be
// properly balanced.

// --- Linux without exceptions ---
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options

// --- Linux with exceptions ---
// RUN: clang++ -fautortfm %linux_x64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options

// --- Windows /EHsc ---
// RUN: clang-cl %windows_options /EHsc -fautortfm /c -Xclang -emit-llvm /O1 /Fo%t_win.ll %s && FileCheck %s %filecheck_options --input-file=%t_win.ll

#include "AutoRTFM.h"

extern "C" bool ShouldTailCall();
extern "C" void TailTarget(void* Arg);
extern "C" void NormalTarget(void* Arg);

// A forceinline function containing a musttail call.
// When inlined, the musttail decays to a regular call.
__attribute__((always_inline))
[[clang::autortfm(autortfm_mode_internal)]]
inline void InlinedWithMustTail(void* Arg)
{
	if (ShouldTailCall())
	{
		[[clang::musttail]] return TailTarget(Arg);
	}
	else
	{
		NormalTarget(Arg);
	}
}

// An internal function that calls the forceinline function above.
// After inlining, the musttail from InlinedWithMustTail decays.
[[clang::autortfm(autortfm_mode_internal), clang::noinline]]
void Caller(void* Arg)
{
	InlinedWithMustTail(Arg);
}

// CHECK-LABEL: define {{.*}}Caller
// CHECK-NOT: autortfm_begin_mode
// CHECK-NOT: autortfm_end_mode
// CHECK: ret
