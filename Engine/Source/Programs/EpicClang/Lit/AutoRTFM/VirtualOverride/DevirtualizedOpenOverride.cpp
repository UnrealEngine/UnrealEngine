// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Regression test for the open-override-of-enable-base devirtualization
// hazard. The frontend does not wrap virtual call sites with mode markers
// (the callee FunctionDecl is unknown at the call site), so if the
// optimizer devirtualizes a virtual call to an open override and inlines
// the open body directly into the closed clone of the caller, the
// inlined writes would have no surrounding mode marker - the
// ClosedInstrumentationVisitor would record them transactionally and no
// autortfm_maybe_throw would be emitted at the open<->closed boundary.
//
// The EarlyPass mitigates this with RewireOpenFunctionAddressTakes: every
// non-call use of an open function (including vtable initializers) is
// redirected to an enable-mode wrapper that brackets a direct call to
// the open function with begin_mode(open) / end_mode(open) markers. The
// optimizer can then freely inline the wrapper - the markers come with
// the inlined body, and ConvertModeMarkers converts end_mode in the
// closed clone to maybe_throw at the boundary.
//
// The hazard would manifest under both plain -O3 and ThinLTO link-time
// optimization. This test asserts the fix holds for both.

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

struct Base
{
    virtual void Write(int* Pointer) = 0;
};

// `final` and `always_inline` give LLVM every reason to devirtualize and
// inline the virtual call below. The fix has to hold even in this most
// aggressive case.
struct Derived final : Base
{
    [[clang::always_inline]] AUTORTFM_OPEN void Write(int* Pointer) override
    {
        *Pointer = 42;
    }
};

extern "C" void ClosedFn(int* Pointer)
{
    Derived D;
    Base* B = &D;
    B->Write(Pointer);
}

// The closed clone contains the open store WITHOUT any autortfm_record_write
// instrumentation, and has autortfm_maybe_throw at the boundary.
// CHECK-LABEL: define {{.*}} @__RTFM.ClosedFn(
// CHECK-NOT:     call void @autortfm_record_write
// CHECK:         call void @autortfm_maybe_throw
// CHECK:         ret void
