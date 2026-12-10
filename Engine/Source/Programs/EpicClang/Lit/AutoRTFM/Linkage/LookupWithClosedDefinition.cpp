// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Verifies that linking two TUs - one containing a closed call site to Foo,
// the other containing the definition of Foo (and therefore the closed clone
// __RTFM.Foo created by the InstrumentationPass) - resolves correctly under
// both LTO and non-LTO builds.
//
// The same source file is compiled twice using -DDEFINER to switch between
// the caller TU (default) and the definer TU (with -DDEFINER). Together
// they exercise the open->closed lookup mechanism end-to-end.

// === Per-TU compile (stand-in for "non-LTO": each TU is compiled
//     independently to bitcode and we verify the InstrumentationPass laid
//     down the lookup machinery and the closed clone respectively) ===
//
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -O2 -S -emit-llvm -o - %s | FileCheck %s %filecheck_options --check-prefix=CALLER
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -O2 -S -emit-llvm -DDEFINER -o - %s | FileCheck %s %filecheck_options --check-prefix=DEFINER
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -O2 -S -emit-llvm -o - %s | FileCheck %s %filecheck_options --check-prefix=CALLER
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -O2 -S -emit-llvm -DDEFINER -o - %s | FileCheck %s %filecheck_options --check-prefix=DEFINER
// RUN: clang-cl %windows_options -fautortfm /clang:-O2 /c -Xclang -emit-llvm /Fo%t_caller_win.bc %s
// RUN: FileCheck %s %filecheck_options --input-file=%t_caller_win.bc --check-prefix=CALLER
// RUN: clang-cl %windows_options -fautortfm /clang:-O2 /DDEFINER /c -Xclang -emit-llvm /Fo%t_definer_win.bc %s
// RUN: FileCheck %s %filecheck_options --input-file=%t_definer_win.bc --check-prefix=DEFINER

// === LTO post-link check: produce bitcode for both halves, link them with
//     llvm-link to form the merged LTO module, then run the LTO post-link
//     optimization pipeline (with internalization for non-exported globals)
//     and verify the merged module sees the closed clone as defined and
//     reachable from the caller. ===
//
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -O0 -flto=thin -c -o %t_lto_caller_lin64.bc %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -O0 -flto=thin -DDEFINER -c -o %t_lto_definer_lin64.bc %s
// RUN: llvm-link %t_lto_caller_lin64.bc %t_lto_definer_lin64.bc -o %t_lto_linked_lin64.bc
// RUN: opt -passes='internalize<preserve-gv=CallFoo;preserve-gv=Foo>,thinlto<O2>' %t_lto_linked_lin64.bc -o %t_lto_lin64_opt.bc -S
// RUN: FileCheck %s %filecheck_options --input-file=%t_lto_lin64_opt.bc --check-prefix=LTO
//
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -O0 -flto=thin -c -o %t_lto_caller_linaarch.bc %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -O0 -flto=thin -DDEFINER -c -o %t_lto_definer_linaarch.bc %s
// RUN: llvm-link %t_lto_caller_linaarch.bc %t_lto_definer_linaarch.bc -o %t_lto_linked_linaarch.bc
// RUN: opt -passes='internalize<preserve-gv=CallFoo;preserve-gv=Foo>,thinlto<O2>' %t_lto_linked_linaarch.bc -o %t_lto_linaarch_opt.bc -S
// RUN: FileCheck %s %filecheck_options --input-file=%t_lto_linaarch_opt.bc --check-prefix=LTO
//
// RUN: clang-cl %windows_options -fautortfm /clang:-O0 /clang:-flto=thin /c -Xclang -emit-llvm /Fo%t_lto_caller_win.bc %s
// RUN: clang-cl %windows_options -fautortfm /clang:-O0 /clang:-flto=thin /DDEFINER /c -Xclang -emit-llvm /Fo%t_lto_definer_win.bc %s
// RUN: llvm-link %t_lto_caller_win.bc %t_lto_definer_win.bc -o %t_lto_linked_win.bc
// RUN: opt -passes='internalize<preserve-gv=CallFoo;preserve-gv=Foo>,thinlto<O2>' %t_lto_linked_win.bc -o %t_lto_win_opt.bc -S
// RUN: FileCheck %s %filecheck_options --input-file=%t_lto_win_opt.bc --check-prefix=LTO

#include "AutoRTFM.h"

#if defined(DEFINER)

// The "definer" TU - provides the body of Foo, which the InstrumentationPass
// clones into __RTFM.Foo.
extern "C" void Foo() {}

// DEFINER: define {{[^@]+}}@__RTFM.Foo
// DEFINER-NOT: declare {{.*}} @__RTFM.Foo

#else

// The "caller" TU - issues a closed call to Foo, which the
// InstrumentationPass routes through the cached_var/$lookup mechanism.
extern "C" void Foo();

extern "C" void CallFoo()
{
    (void)AutoRTFM::Close([]
    {
        Foo();
    });
}

// CALLER-DAG: @"__RTFM.$cached_var.Foo" = {{.*}}global ptr @__RTFM.Foo
// CALLER-DAG: declare {{.*}} @__RTFM.Foo

#endif

// After the merged LTO unit is optimized, the closed clone __RTFM.Foo must
// be a defined function that closed calls reach. (We don't pin down whether
// the lookup mechanism survives or gets folded into a direct call - both
// outcomes correctly reach __RTFM.Foo. We do require __RTFM.Foo to be
// defined, not just declared.)
//
// LTO: define {{[^@]+}}@__RTFM.Foo
