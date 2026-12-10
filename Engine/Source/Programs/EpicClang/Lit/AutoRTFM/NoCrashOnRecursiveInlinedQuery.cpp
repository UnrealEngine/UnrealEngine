// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: not clang++ -fautortfm -fno-exceptions %linux_x64_options -fsyntax-only %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -fno-exceptions %linux_aarch64_options -fsyntax-only %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang-cl %windows_options -fautortfm /c -Xclang -fsyntax-only %s 2>&1 | FileCheck %s %filecheck_options

// Regression test for an AutoRTFM frontend crash. Resolving a call to a
// [[clang::autortfm_inlined_query]] wrapper analyses that wrapper's body, and a
// body that queries a second wrapper resolves that one in turn. A wrapper whose
// body queries its way back to itself made that recursion unbounded and the
// frontend ran out of stack. A cycle never bottoms out at a C-API query, so the
// expected behavior is to treat it as an unrecognized guard shape, which leaves
// the calls below unguarded and reports them, rather than to crash.

#include "AutoRTFM.h"

AUTORTFM_DISABLE void Disabled();

// Directly self-recursive.
[[clang::autortfm_inlined_query]] bool SelfRecursiveQuery()
{
    return SelfRecursiveQuery();
}

// Mutually recursive, through a second wrapper.
[[clang::autortfm_inlined_query]] bool PingQuery();

[[clang::autortfm_inlined_query]] bool PongQuery()
{
    return PingQuery();
}

[[clang::autortfm_inlined_query]] bool PingQuery()
{
    return PongQuery();
}

// CHECK: error: call to AutoRTFM-disabled function 'Disabled'
void CallsThroughSelfRecursiveQuery()
{
    if (SelfRecursiveQuery())
    {
    }
    Disabled();
}

// CHECK: error: call to AutoRTFM-disabled function 'Disabled'
void CallsThroughMutuallyRecursiveQuery()
{
    if (PingQuery())
    {
    }
    Disabled();
}

// CHECK-NOT: PLEASE submit a bug report
// CHECK-NOT: Stack dump
