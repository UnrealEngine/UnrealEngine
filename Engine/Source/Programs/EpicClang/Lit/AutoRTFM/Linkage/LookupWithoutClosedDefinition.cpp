// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Verifies that when closed code calls an external function whose closed clone
// is not present in the LTO unit, the lookup mechanism's call to
// autortfm_lookup_function() survives the LTO optimization pipeline.
//
// This is the regression test for the LTO miscompile that occurred when the
// closed clone declaration's address was foldable in `icmp eq cached_var, sentinel`.
// areGlobalsPotentiallyEqual() in ConstantFold.cpp could fold the comparison to
// a constant once $lookup.<name> was inlined under LTO, the slow path was DCE'd,
// and the lookup mechanism was silently bypassed. The fix marks the closed clone
// declaration with `unnamed_addr` (and uses ExternalWeakLinkage on platforms that
// support it cleanly), which puts the symbol in `isGlobalUnsafeForEquality` and
// blocks the fold in evaluateICmpRelation().

// === Per-TU IR check (stand-in for "non-LTO": the lookup mechanism must be
//     emitted into each translation unit's bitcode by the InstrumentationPass) ===
//
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -O2 -S -emit-llvm -o - %s | FileCheck %s %filecheck_options --check-prefix=COMPILE
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -O2 -S -emit-llvm -o - %s | FileCheck %s %filecheck_options --check-prefix=COMPILE
// RUN: clang-cl %windows_options -fautortfm /clang:-O2 /c -Xclang -emit-llvm /Fo%t_compile_win.bc %s
// RUN: FileCheck %s %filecheck_options --input-file=%t_compile_win.bc --check-prefix=COMPILE

// === LTO post-link check: simulate the optimization pipeline the linker
//     applies when consuming bitcode in a (Thin)LTO build, including the
//     internalization step that lets non-exported linkonce_odr globals be
//     reasoned about as if they were internal. The slow-path call to
//     autortfm_lookup_function() must survive optimization. ===
//
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -O0 -flto=thin -c -o %t_lto_lin64.bc %s
// RUN: opt -passes='internalize<preserve-gv=CallMissing>,thinlto<O2>' %t_lto_lin64.bc -o %t_lto_lin64_opt.bc -S
// RUN: FileCheck %s %filecheck_options --input-file=%t_lto_lin64_opt.bc --check-prefix=LTO
//
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -O0 -flto=thin -c -o %t_lto_linaarch.bc %s
// RUN: opt -passes='internalize<preserve-gv=CallMissing>,thinlto<O2>' %t_lto_linaarch.bc -o %t_lto_linaarch_opt.bc -S
// RUN: FileCheck %s %filecheck_options --input-file=%t_lto_linaarch_opt.bc --check-prefix=LTO
//
// RUN: clang-cl %windows_options -fautortfm /clang:-O0 /clang:-flto=thin /c -Xclang -emit-llvm /Fo%t_lto_win.bc %s
// RUN: opt -passes='internalize<preserve-gv=CallMissing>,thinlto<O2>' %t_lto_win.bc -o %t_lto_win_opt.bc -S
// RUN: FileCheck %s %filecheck_options --input-file=%t_lto_win_opt.bc --check-prefix=LTO

#include "AutoRTFM.h"

// MissingFoo's closed clone is intentionally not provided in this TU and there
// is no other TU linked alongside it - the lookup mechanism is the only path
// the closed call site has to reach the function at runtime, via
// autortfm_lookup_function().
extern "C" void MissingFoo();

extern "C" void CallMissing()
{
    (void)AutoRTFM::Close([]
    {
        MissingFoo();
    });
}

// COMPILE: @"__RTFM.$cached_var.MissingFoo" = {{.*}}global ptr @__RTFM.MissingFoo
// COMPILE: call preserve_mostcc ptr @autortfm_lookup_function(ptr {{[^@]*}}@MissingFoo

// After the LTO post-link optimization pipeline has run (inlining +
// constant folding + DCE), the slow-path call to autortfm_lookup_function
// must still be reachable for MissingFoo specifically. If it is folded out,
// closed code that hits this path will silently bypass
// autortfm_lookup_function() at runtime. (Note: the lambda invoker for the
// AutoRTFM::Close() call site has its own unrelated autortfm_lookup_function
// call - we pin the check to @MissingFoo to make sure we're testing the
// right call.)
// LTO: {{(tail )?}}call preserve_mostcc ptr @autortfm_lookup_function(ptr {{[^@]*}}@MissingFoo
