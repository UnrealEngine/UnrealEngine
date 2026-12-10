// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: not clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /Od /Fo%t.ll %s 2>&1 | FileCheck %s %filecheck_options

// AUTORTFM_* must appear on the canonical (first) declaration of a
// function so mode resolution (keyed by getCanonicalDecl) and CodeGen
// (which examines the definition decl) agree.
//
// Error recovery: when the attribute is dropped off the redecl, it is
// also copied (as implicit) onto the canonical decl so downstream mode
// resolution and CodeGen see the function in the user's intended mode.
// This suppresses the cascade enable->disable error that would
// otherwise fire if the body itself calls another disabled function.
// The body of GetTypeHash below calls another AUTORTFM_DISABLE function
// to exercise that recovery path.

#include "AutoRTFM.h"

AUTORTFM_DISABLE static unsigned DisabledCallee(int x);

struct VWidget
{
    int Value;
    // First (canonical) declaration: a friend declaration. Cannot carry
    // [[clang::autortfm(...)]] in any syntactic position.
    friend unsigned GetTypeHash(VWidget);
};

// Second declaration / definition: AUTORTFM_DISABLE here is rejected
// because the canonical decl (the friend above) doesn't carry it. The
// call to another disabled function inside the body would normally
// trigger a cascade enable->disable error; error recovery copies the
// attribute onto the canonical so the validator sees this function as
// disabled and stays quiet.
AUTORTFM_DISABLE unsigned GetTypeHash(VWidget v)
{
    return DisabledCallee(v.Value);
}

AUTORTFM_DISABLE static unsigned DisabledCallee(int x)
{
    return static_cast<unsigned>(x);
}

// CHECK: error: '{{(clang::)?}}autortfm' attribute does not appear on the first declaration
// CHECK: note: previous declaration is here
// CHECK: note: the first declaration is a friend declaration which cannot carry '{{(clang::)?}}autortfm'; add a namespace-scope forward declaration of the function with '{{(clang::)?}}autortfm' before the class definition
// CHECK-NOT: error: call to AutoRTFM-disabled
