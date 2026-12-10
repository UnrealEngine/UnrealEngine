// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fexceptions -Xclang -disable-llvm-passes %linux_x64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options

// Tests that the Clang frontend's call-site mode-marker emitter
// (CGCall.cpp::EmitCall) inserts cleanup handling on the unwind path of
// invoke instructions to open / internal functions under Itanium EH
// (Linux). Without these cleanups, autortfm_end_mode (and therefore
// autortfm_maybe_throw after ConvertModeMarkers) is skipped when the
// callee throws, silently bypassing the transaction abort check.
//
// LLVM passes are disabled so the raw frontend IR is observable.

#include "AutoRTFM.h"

[[clang::autortfm(autortfm_mode_open)]] void OpenMayThrow();
[[clang::autortfm(autortfm_mode_internal)]] void InternalMayThrow();

// CHECK-LABEL: define {{.*}} void @SingleInvokeOpen()
// CHECK:         %[[SLOT:[a-z0-9.]+]] = alloca ptr
// CHECK:         %[[H:[a-z0-9.]+]] = call ptr @autortfm_begin_mode(i32 3)
// CHECK:         store ptr %[[H]], ptr %[[SLOT]]
// CHECK:         invoke void @{{.*}}OpenMayThrow
// The unwind destination runs end_mode via the EHScopeStack-pushed cleanup.
// CHECK:         landingpad
// CHECK:         load ptr, ptr %[[SLOT]]
// CHECK:         call void @autortfm_end_mode(
extern "C" void SingleInvokeOpen()
{
    try
    {
        OpenMayThrow();
    }
    catch (...)
    {
    }
}

// CHECK-LABEL: define {{.*}} void @SingleInvokeInternal()
// CHECK:         %[[SLOT2:[a-z0-9.]+]] = alloca ptr
// CHECK:         %[[H2:[a-z0-9.]+]] = call ptr @autortfm_begin_mode(i32 4)
// CHECK:         store ptr %[[H2]], ptr %[[SLOT2]]
// CHECK:         invoke void @{{.*}}InternalMayThrow
// CHECK:         landingpad
// CHECK:         load ptr, ptr %[[SLOT2]]
// CHECK:         call void @autortfm_end_mode(
extern "C" void SingleInvokeInternal()
{
    try
    {
        InternalMayThrow();
    }
    catch (...)
    {
    }
}
