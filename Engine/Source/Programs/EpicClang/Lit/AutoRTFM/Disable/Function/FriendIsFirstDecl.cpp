// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /Od /Fo%t_winOd.ll %s && FileCheck %s %filecheck_options --input-file=%t_winOd.ll
// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /O1 /Fo%t_winO1.ll %s && FileCheck %s %filecheck_options --input-file=%t_winO1.ll
// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /O2 /Fo%t_winO2.ll %s && FileCheck %s %filecheck_options --input-file=%t_winO2.ll

// AUTORTFM_DISABLE on a function whose class wants to befriend it: the
// attribute must appear on the canonical (first) declaration, which
// cannot be the friend declaration since friend forward declarations
// reject [[clang::autortfm(...)]]. The supported pattern is a
// namespace-scope forward declaration with the attribute placed before
// the class definition; the friend declaration is then a redeclaration
// and the namespace-scope definition (or another redeclaration) follows.

#include "AutoRTFM.h"

// CHECK-NOT: IS_CALLED_IN_CLOSED
extern "C" void IS_CALLED_IN_CLOSED();
static UE_AUTORTFM_FORCENOINLINE void Callee()
{
    if (autortfm_is_closed()) { IS_CALLED_IN_CLOSED(); }
}

// Namespace-scope forward declaration carries AUTORTFM_DISABLE. This is
// the canonical decl, observed by both mode resolution and CodeGen.
AUTORTFM_DISABLE void Disabled();

struct Friendly
{
    // Redeclaration as a friend. The friend forward declaration cannot
    // carry [[clang::autortfm(...)]], but the canonical decl above
    // already carries it.
    friend void Disabled();
};

// Definition. Another redeclaration; the attribute is optional here
// since the canonical decl already has it, but repeating it is fine.
AUTORTFM_DISABLE void Disabled()
{
    Callee();
}
