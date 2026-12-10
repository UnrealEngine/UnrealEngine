// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options

// A disabled call guarded by autortfm_is_context_status(autortfm_status_X)
// for X != autortfm_status_on_track should not produce a validation error.
// Closed code only runs when the status is autortfm_status_on_track, so a
// successful (true) result from autortfm_is_context_status(X) for any
// other X proves we are not in closed code.

#include "AutoRTFM.h"

extern "C" AUTORTFM_DISABLE void DisabledFunction();
extern "C" void OtherWork();

// (A) if (IsContextStatus(idle)) { disabled; }
// The then-arm runs only when status == idle, which is not closed.
// CHECK: void @__RTFM.GuardedByIdle()
extern "C" void GuardedByIdle()
{
    if (autortfm_is_context_status(autortfm_status_idle))
    {
        DisabledFunction();
    }
}

// (B) Early-return-on-not-idle pattern. Mirrors the engine's
//     `if (!AutoRTFM::IsIdle()) return ...;` shape: the disabled
//     call after the if is reachable only when status was idle.
// CHECK: void @__RTFM.EarlyReturnOnNotIdle()
extern "C" void EarlyReturnOnNotIdle()
{
    if (!autortfm_is_context_status(autortfm_status_idle))
    {
        OtherWork();
        return;
    }
    DisabledFunction();
}

// (C) Same shape with a different non-on_track status to confirm the
//     recognizer treats every non-on_track status as not-closed-sense.
// CHECK: void @__RTFM.GuardedByCommitting()
extern "C" void GuardedByCommitting()
{
    if (autortfm_is_context_status(autortfm_status_committing))
    {
        DisabledFunction();
    }
}

// (D) GetContextStatus() == idle equality compare, then-arm is open.
// CHECK: void @__RTFM.GetContextStatusEqualsIdle()
extern "C" void GetContextStatusEqualsIdle()
{
    if (autortfm_get_context_status() == autortfm_status_idle)
    {
        DisabledFunction();
    }
}

// (E) GetContextStatus() != idle: else-arm is open.
// CHECK: void @__RTFM.GetContextStatusNotEqualsIdle()
extern "C" void GetContextStatusNotEqualsIdle()
{
    if (autortfm_get_context_status() != autortfm_status_idle)
    {
        OtherWork();
    }
    else
    {
        DisabledFunction();
    }
}
