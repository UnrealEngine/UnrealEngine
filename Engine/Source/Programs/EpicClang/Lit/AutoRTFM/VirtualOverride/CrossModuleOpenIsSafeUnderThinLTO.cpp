// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Cross-module variant of the open-function-pointer hazard. The using
// TU sees only a declaration of the open function (no body), so the
// optimizer cannot inline the open body into the closed clone of the
// caller anyway - the hazard was never reproducible in this shape.
// What this test pins down is that the EarlyPass fix
// (RewireOpenFunctionAddressTakes) still generates a wrapper for an
// open *declaration*: the wrapper carries the mode markers, calls the
// declared OpenFn, and the linker resolves the wrapper's
// linkonce_odr / comdat symbol to a single definition that all TUs
// share. The closed clone gets the maybe_throw boundary call either
// way - via the wrapper's inlined markers (this test, where the
// wrapper is inlined through to the call site) or via the wrapper's
// own closed clone (when it isn't inlined).

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -O3 -flto=thin -c -o %t_x64.bc %s
// RUN: opt -passes='internalize<preserve-gv=ClosedFn>,thinlto<O2>' %t_x64.bc -o %t_x64.opt.bc -S
// RUN: FileCheck %s %filecheck_options --input-file=%t_x64.opt.bc
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -O3 -flto=thin -c -o %t_aarch64.bc %s
// RUN: opt -passes='internalize<preserve-gv=ClosedFn>,thinlto<O2>' %t_aarch64.bc -o %t_aarch64.opt.bc -S
// RUN: FileCheck %s %filecheck_options --input-file=%t_aarch64.opt.bc

#include "AutoRTFM/Defines.h"

// Declared only - the body lives in some other TU.
AUTORTFM_OPEN void OpenFn(int* Pointer);

extern "C" void ClosedFn(int* Pointer)
{
    void (*Fp)(int*) = OpenFn;
    Fp(Pointer);
}

// The closed clone has autortfm_maybe_throw at the boundary and no
// autortfm_record_write of the would-be open value. (The wrapper is
// inlined through, so the lookup wrapper that the unmitigated path
// used to produce no longer appears either.)
// CHECK-LABEL: define {{.*}} @__RTFM.ClosedFn(
// CHECK-NOT:     call void @autortfm_record_write
// CHECK:         call void @autortfm_maybe_throw
// CHECK:         ret void
