// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Calling a disabled function through an internal function should be permitted.
// Internal mode acts as a boundary (like open) -- the disabled call is inside
// an internal region and should not produce a compile error.
//
// When DisabledInline (disable mode) is inlined inside InternalFunction
// (internal mode), the stack becomes [internal, disable] with disable on top.
// ComputeModeSkipSet() must check whether ANY ancestor in the stack is a skip
// mode, not just the top, so the internal boundary shields the disabled call.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options

#include "AutoRTFM.h"

extern "C" void AnExternalFunction();

// This disabled function is noinline, so it remains as a call instruction.
// Its call from inside DisabledInline (which is inlined) creates the scenario
// where begin_mode(disable) sits on top of begin_mode(internal) in the stack.
extern "C" AUTORTFM_DISABLE [[clang::noinline]] void DisabledNoinline()
{
	AnExternalFunction();
}

// This disabled function IS inlined, pushing begin_mode(disable) onto the stack.
AUTORTFM_DISABLE inline void DisabledInline()
{
	DisabledNoinline();
}

// Internal function — acts as a boundary shielding the disabled calls.
extern "C" [[clang::autortfm(autortfm_mode_internal)]] inline void InternalFunction()
{
	DisabledInline();
}

// No compile error should be produced. The disabled calls are transitively
// inside an internal region, which shields them from the closed context.
// CHECK-LABEL: void @__RTFM.EnabledFunction()
// CHECK-NOT:   error
// CHECK:       call void @DisabledNoinline
// CHECK:       ret
extern "C" void EnabledFunction()
{
	InternalFunction();
}
