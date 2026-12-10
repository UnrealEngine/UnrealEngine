// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Function-pointer counterpart to DevirtualizedOpenOverride.cpp. The
// frontend cannot wrap indirect call sites with mode markers (no callee
// FunctionDecl is visible there), so if the optimizer constant-folds a
// function pointer that points to an open function and then inlines the
// open body directly into the closed clone of the caller, the inlined
// writes would be recorded transactionally with no maybe_throw at the
// would-be open<->closed boundary. Same root cause as the virtual
// hazard - just indirected through a function pointer instead of a
// vtable slot.
//
// The EarlyPass mitigates this with RewireOpenFunctionAddressTakes:
// the assignment `fp = OpenFn` is rewritten at the IR level to
// `fp = <wrapper>` where the wrapper brackets a direct call to OpenFn
// with begin_mode(open) / end_mode(open) markers. When the optimizer
// later inlines the wrapper, the markers come along; when it doesn't,
// the wrapper's own closed clone handles the boundary.
//
// The hazard would manifest under both plain -O3 and ThinLTO link-time
// optimization. This test asserts the fix holds for both. The file
// lives in lit/VirtualOverride/ alongside DevirtualizedOpenOverride.cpp
// because the two cases share the same fix.

// Plain -O3 (no LTO):
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O3 -o - %s 2>&1 | FileCheck %s %filecheck_options

// -O3 -flto=thin compile + simulated post-link ThinLTO optimization:
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -O3 -flto=thin -c -o %t_x64.bc %s
// RUN: opt -passes='internalize<preserve-gv=ClosedFn>,thinlto<O2>' %t_x64.bc -o %t_x64.opt.bc -S
// RUN: FileCheck %s %filecheck_options --input-file=%t_x64.opt.bc
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -O3 -flto=thin -c -o %t_aarch64.bc %s
// RUN: opt -passes='internalize<preserve-gv=ClosedFn>,thinlto<O2>' %t_aarch64.bc -o %t_aarch64.opt.bc -S
// RUN: FileCheck %s %filecheck_options --input-file=%t_aarch64.opt.bc

#include "AutoRTFM/Defines.h"

// Body in this TU + small + inlinable would, without the fix, give the
// optimizer everything it needs to constant-fold the function pointer
// below to OpenFn and then inline the body straight into the closed
// clone of ClosedFn.
AUTORTFM_OPEN void OpenFn(int* Pointer)
{
    *Pointer = 42;
}

extern "C" void ClosedFn(int* Pointer)
{
    void (*Fp)(int*) = OpenFn;
    Fp(Pointer);
}

// The closed clone contains the open store WITHOUT any autortfm_record_write
// instrumentation, and has autortfm_maybe_throw at the boundary.
// CHECK-LABEL: define {{.*}} @__RTFM.ClosedFn(
// CHECK-NOT:     call void @autortfm_record_write
// CHECK:         call void @autortfm_maybe_throw
// CHECK:         ret void
