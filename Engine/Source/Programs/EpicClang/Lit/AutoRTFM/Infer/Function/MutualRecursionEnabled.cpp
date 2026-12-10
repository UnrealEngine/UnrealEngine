// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O2 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O2 -o - %s 2>&1 | FileCheck %s %filecheck_options

// Verifies that a strongly-connected component of mutually-recursive
// infer functions with no reachable disabled callees resolves to enable
// (the default for unconstrained infer functions).
//
// Both A and B should be cloned with the `__RTFM.` prefix in the IR,
// indicating that they were treated as enable mode.

#include "AutoRTFM.h"

extern "C" AUTORTFM_INFER void InferA(int);

extern "C" AUTORTFM_INFER void InferB(int I)
{
    if (I > 0)
    {
        InferA(I - 1);
    }
}

extern "C" AUTORTFM_INFER void InferA(int I)
{
    if (I > 0)
    {
        InferB(I - 1);
    }
}

// Drives instantiation of the closed clones: an enabled caller forces
// both mutually-recursive infer functions to be reachable.
extern "C" void EnabledEntry() { InferA(5); }

// CHECK-DAG: @__RTFM.InferA
// CHECK-DAG: @__RTFM.InferB

static_assert(AUTORTFM_MODE_OF(&InferA) == autortfm_mode_enable,
              "mutually recursive infer functions with no disabled callees "
              "should resolve to enable");
static_assert(AUTORTFM_MODE_OF(&InferB) == autortfm_mode_enable,
              "every member of an infer SCC with no disabled callees should "
              "resolve to enable");
