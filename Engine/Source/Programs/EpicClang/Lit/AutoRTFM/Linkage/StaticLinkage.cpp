// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Caller TU.
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -Xclang -mllvm -Xclang -autortfm-closed-static-linkage -O2 -S -emit-llvm -o %t_caller_lin64.ll %s
// RUN: FileCheck %s %filecheck_options --input-file=%t_caller_lin64.ll --check-prefix=CALLER
// RUN: FileCheck %s %filecheck_options --input-file=%t_caller_lin64.ll --check-prefix=NOLOOKUP
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -Xclang -mllvm -Xclang -autortfm-closed-static-linkage -O2 -S -emit-llvm -o %t_caller_linaarch.ll %s
// RUN: FileCheck %s %filecheck_options --input-file=%t_caller_linaarch.ll --check-prefix=CALLER
// RUN: FileCheck %s %filecheck_options --input-file=%t_caller_linaarch.ll --check-prefix=NOLOOKUP
// RUN: clang-cl %windows_options -fautortfm -Xclang -mllvm -Xclang -autortfm-closed-static-linkage /clang:-O2 /c -Xclang -emit-llvm /Fo%t_caller_win.bc %s
// RUN: FileCheck %s %filecheck_options --input-file=%t_caller_win.bc --check-prefix=CALLER
// RUN: FileCheck %s %filecheck_options --input-file=%t_caller_win.bc --check-prefix=NOLOOKUP

// Definer TU.
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -Xclang -mllvm -Xclang -autortfm-closed-static-linkage -O2 -S -emit-llvm -DDEFINER -o %t_definer_lin64.ll %s
// RUN: FileCheck %s %filecheck_options --input-file=%t_definer_lin64.ll --check-prefix=DEFINER

// Object symbols.
// RUN: clang++ --driver-mode=g++ -fautortfm -fno-exceptions %linux_x64_options -Xclang -mllvm -Xclang -autortfm-closed-static-linkage -O2 -c -o %t_caller.o %s
// RUN: clang++ --driver-mode=g++ -fautortfm -fno-exceptions %linux_x64_options -Xclang -mllvm -Xclang -autortfm-closed-static-linkage -O2 -DDEFINER -c -o %t_definer.o %s
// RUN: llvm-nm --undefined-only %t_caller.o | FileCheck %s %filecheck_options --check-prefix=CALLEROBJ

// Linking both halves.
// RUN: clang++ %linux_x64_options -fuse-ld=lld -nostdlib -Wl,-e,CallDeclared -Wl,--unresolved-symbols=ignore-all -o %t.elf %t_caller.o %t_definer.o
// RUN: llvm-nm --defined-only %t.elf | FileCheck %s %filecheck_options --check-prefix=NM

// Linking the caller on its own.
// RUN: not clang++ %linux_x64_options -fuse-ld=lld -nostdlib -Wl,-e,CallDeclared -Wl,--error-limit=0 -o %t_missing.elf %t_caller.o 2>&1 | FileCheck %s %filecheck_options --check-prefix=MISSING

// Verifies -autortfm-closed-static-linkage. With that option a closed call to a
// known named function names the callee's `__RTFM.` symbol directly instead of
// resolving it at run time through autortfm_lookup_function, and the closed
// variant becomes a strong undefined symbol so the link fails when no
// translation unit provides it.
//
// The same source file is compiled twice using -DDEFINER to switch between the
// caller TU (default), which only declares the callees, and the definer TU
// (with -DDEFINER), which defines them and therefore emits the closed variants
// the caller names. Linking the two objects together checks that the caller's
// closed call sites resolve, and that neither the instrumented clone nor the
// open-mode trampoline is defined twice across them.

#include "AutoRTFM.h"

#if defined(DEFINER)

extern "C" void Declared() {}

extern "C" AUTORTFM_OPEN void DeclaredOpen() {}

// The definer emits an instrumented clone for Declared and a closed-to-open
// trampoline for DeclaredOpen. Both are definitions.
// DEFINER-DAG: define {{[^@]+}}@__RTFM.Declared(
// DEFINER-DAG: define {{[^@]+}}@__RTFM.DeclaredOpen(

#else

extern "C" void Declared();

extern "C" AUTORTFM_OPEN void DeclaredOpen();

extern "C" void CallDeclared()
{
    (void)AutoRTFM::Close([]
    {
        Declared();
        DeclaredOpen();
    });
}

// The closed call site names the closed symbol directly, and that symbol is
// only declared here, since the definer provides the body. Emitting either
// closed variant here as well would collide with the definer's copy at link
// time.
// CALLER-DAG: declare {{.*}}@__RTFM.Declared(
// CALLER-DAG: call void @__RTFM.Declared(
// NOLOOKUP-NOT: define {{.*}}@__RTFM.Declared(
// NOLOOKUP-NOT: define {{.*}}@__RTFM.DeclaredOpen(

// Static linkage replaces the run-time lookup entirely for these callees. There
// is no cached_var, no $lookup or $lookup_and_call wrapper, and no
// autortfm_lookup_function call naming them.
// NOLOOKUP-NOT: __RTFM.$lookup{{[^ ]*}}.Declared
// NOLOOKUP-NOT: __RTFM.$cached_var.Declared
// NOLOOKUP-NOT: autortfm_lookup_function(ptr {{[^@]*}}@Declared

// The closed variant is referenced but not defined, so the linker has to find
// it or fail. A weak or absent reference would silently skip the check.
// CALLEROBJ: U __RTFM.Declared

#endif

// Each closed symbol is defined exactly once in the linked image. llvm-nm
// prints `T` for a .text definition and sorts alphabetically.
// NM: T __RTFM.Declared
// NM-NOT: T __RTFM.Declared
// NM: T __RTFM.DeclaredOpen
// NM-NOT: T __RTFM.DeclaredOpen

// MISSING: undefined symbol: __RTFM.Declared
