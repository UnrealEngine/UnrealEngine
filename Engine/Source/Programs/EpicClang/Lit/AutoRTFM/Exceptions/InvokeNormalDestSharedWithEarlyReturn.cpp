// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fexceptions -Xclang -disable-llvm-passes %linux_x64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fexceptions -Xclang -disable-llvm-passes %linux_x64_options -S -emit-llvm -O0 -o %t.ll %s
// RUN: opt -passes=verify -S -o /dev/null %t.ll

// Tests that the Clang frontend handles the case where a call to an
// open / internal function (which gets a begin_mode / end_mode wrap and
// can throw) is followed by code that's also reachable from an early
// `return` path.
//
// LLVM passes are disabled so the raw frontend IR is observable.

#include "AutoRTFM.h"

[[clang::autortfm(autortfm_mode_internal)]] void InternalMayThrow();

// CHECK-LABEL: define {{.*}} void @InvokeNormalDestSharedWithEarlyReturn(
// CHECK:         %[[SLOT:[a-z0-9.]+]] = alloca ptr
// On the do-invoke path: begin_mode, store, invoke.
// CHECK:         %[[H:[a-z0-9.]+]] = call ptr @autortfm_begin_mode(i32 4)
// CHECK:         store ptr %[[H]], ptr %[[SLOT]]
// CHECK:         invoke void @{{.*}}InternalMayThrow
// On the normal continuation: load and end_mode before merging.
// CHECK:         load ptr, ptr %[[SLOT]]
// CHECK:         call void @autortfm_end_mode(
extern "C" void InvokeNormalDestSharedWithEarlyReturn(bool cond)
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
