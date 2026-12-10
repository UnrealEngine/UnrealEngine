// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang-cl %windows_options /EHsc -fautortfm /c -Xclang -emit-llvm -Xclang -disable-llvm-passes /Fo%t.ll %s
// RUN: FileCheck %s %filecheck_options --input-file=%t.ll
// RUN: opt -passes=verify -S -o /dev/null %t.ll

// WinEH counterpart of InvokeNormalDestSharedWithEarlyReturn.cpp. Tests
// that the Clang frontend's call-site mode-marker emitter handles the
// case where a call to an open / internal function (with a begin_mode /
// end_mode wrap, can throw) is followed by code also reachable from an
// early `return`. The IR must still verify under the WinEH personality.
//
// LLVM passes are disabled so the raw frontend IR is observable.

#include "AutoRTFM.h"

[[clang::autortfm(autortfm_mode_internal)]] void InternalMayThrow();

// CHECK-LABEL: define {{.*}} void @InvokeNormalDestSharedWithEarlyReturnWinEH(
// CHECK:         %[[SLOT:[a-z0-9.]+]] = alloca ptr
// On the do-invoke path: begin_mode, store, invoke.
// CHECK:         %[[H:[a-z0-9.]+]] = call ptr @autortfm_begin_mode(i32 4)
// CHECK:         store ptr %[[H]], ptr %[[SLOT]]
// CHECK:         invoke void @{{.*}}InternalMayThrow
// On the normal continuation: load and end_mode before merging.
// CHECK:         load ptr, ptr %[[SLOT]]
// CHECK:         call void @autortfm_end_mode(
extern "C" void InvokeNormalDestSharedWithEarlyReturnWinEH(bool cond)
{
    if (cond)
    {
        return;
    }
    try
    {
        InternalMayThrow();
    }
    catch (...)
    {
    }
}
