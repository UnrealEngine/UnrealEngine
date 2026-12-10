// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Tests that mode markers survive SimplifyCFG and jump threading. When an open
// function with a diamond CFG (branch + merge) is inlined into an enabled
// caller, SimplifyCFG may duplicate or merge blocks containing end_mode. The
// markers must still produce correct instrumentation: neither path instrumented,
// and maybe_throw() at the merge point in the closed clone.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options

#include "AutoRTFM.h"

extern "C" void PathA();
extern "C" void PathB();

extern "C" AUTORTFM_OPEN inline void OpenDiamond(bool Cond)
{
	if (Cond)
		PathA();
	else
		PathB();
}

// --- Closed clone after inlining + SimplifyCFG ---
// Both paths (PathA, PathB) are in the open skip set — NOT instrumented.
// maybe_throw() appears once after the merge point.
// CHECK-LABEL: void @__RTFM.Caller(
// CHECK-NOT:   autortfm_record_write
// CHECK-NOT:   __RTFM.$lookup
// CHECK:       call void @PathA
// CHECK:       call void @PathB
// CHECK:       call void @autortfm_maybe_throw()
// CHECK:       ret
extern "C" void Caller(bool Cond)
{
	OpenDiamond(Cond);
}
