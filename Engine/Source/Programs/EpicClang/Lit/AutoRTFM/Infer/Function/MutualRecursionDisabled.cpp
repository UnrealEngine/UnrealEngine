// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O1 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O1 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O2 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O2 -o - %s 2>&1 | FileCheck %s %filecheck_options

// Verifies that a strongly-connected component of mutually-recursive
// infer functions all resolve to disable together when any member of the
// SCC has an unguarded edge to a disabled callee.
//
// Both A and B should appear as instrumented `__RTFM.` open functions in
// the IR. They should NOT be cloned (a closed clone would imply
// `enable` mode).

#include "AutoRTFM.h"

extern "C" AUTORTFM_DISABLE void DisabledLeaf();

extern "C" AUTORTFM_INFER void InferA(int);

extern "C" AUTORTFM_INFER void InferB(int I)
{
    if (I > 0)
    {
        InferA(I - 1);
    }
    DisabledLeaf();
}

extern "C" AUTORTFM_INFER void InferA(int I)
{
    if (I > 0)
    {
        InferB(I - 1);
    }
}

// Both InferA and InferB must be defined as disable: their open bodies
// are emitted, but no `__RTFM.` closed clones are.
// CHECK-DAG: define dso_local void @InferA
// CHECK-DAG: define dso_local void @InferB
// CHECK-NOT: @__RTFM.InferA
// CHECK-NOT: @__RTFM.InferB

// __autortfm_get_mode resolves both members of the cycle to disable
// during constant evaluation: A reaches B which reaches a disabled leaf,
// and the SCC resolver gives every node in the cycle the same answer.
static_assert(AUTORTFM_MODE_OF(&InferA) == autortfm_mode_disable,
              "mutually recursive infer function reaching disable through "
              "the cycle must resolve to disable");
static_assert(AUTORTFM_MODE_OF(&InferB) == autortfm_mode_disable,
              "every member of an infer SCC reaching disable must resolve "
              "to disable");
