// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang-cl %windows_options /EHsc -fautortfm /c -Xclang -emit-llvm -Xclang -disable-llvm-passes /Fo%t.ll %s
// RUN: FileCheck %s %filecheck_options --input-file=%t.ll

// Tests that the Clang frontend's call-site mode-marker emitter
// (CGCall.cpp::EmitCall) inserts cleanup pads on the unwind path of
// invoke instructions to open / internal functions under WinEH
// (Windows). Without these cleanups, autortfm_end_mode (and therefore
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
// CHECK:         %[[PAD:[a-z0-9.]+]] = cleanuppad within none []
// CHECK:         load ptr, ptr %[[SLOT]]
// CHECK:         call void @autortfm_end_mode(
// CHECK-SAME:        [ "funclet"(token %[[PAD]]) ]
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
// CHECK:         %[[PAD2:[a-z0-9.]+]] = cleanuppad within none []
// CHECK:         load ptr, ptr %[[SLOT2]]
// CHECK:         call void @autortfm_end_mode(
// CHECK-SAME:        [ "funclet"(token %[[PAD2]]) ]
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

// When a call-site mode marker is emitted while we are already inside a
// Windows EH funclet (e.g. an enable-mode function's destructor-cleanup pad
// calling an AUTORTFM_OPEN dtor with a begin_mode/end_mode wrap), the
// begin_mode and end_mode calls must themselves carry the funclet operand
// bundle of the surrounding pad.
// Without the bundle, codegen treats those calls as belonging to the
// parent frame, the funclet's exception state corrupts, and unwinding
// through the cleanup faults with an int 3 on MSVC.
//
// `FScope x; OpenMayThrow();` produces two cleanup pads on the
// unwind edge of OpenMayThrow - first the call-site marker cleanup
// (end_mode only), then the dtor cleanup wrapping ~FScope with
// begin/end_mode. All marker calls in both pads must carry the
// funclet bundle.

struct AUTORTFM_OPEN FScope
{
    [[clang::noinline]] FScope() noexcept;
    [[clang::noinline]] ~FScope() noexcept;
};

// CHECK-LABEL: define {{.*}} void @NestedMarkerInCleanup()
// First cleanup pad: call-site marker for OpenMayThrow.
// CHECK:         %[[MPAD:[a-z0-9.]+]] = cleanuppad within none []
// CHECK:         call void @autortfm_end_mode(
// CHECK-SAME:        [ "funclet"(token %[[MPAD]]) ]
// CHECK:         cleanupret from %[[MPAD]] unwind label
// Second cleanup pad: wraps ~FScope with begin_mode/end_mode.
// CHECK:         %[[DPAD:[a-z0-9.]+]] = cleanuppad within none []
// CHECK:         call ptr @autortfm_begin_mode(i32 3)
// CHECK-SAME:        [ "funclet"(token %[[DPAD]]) ]
// CHECK:         call void @"??1FScope@@QEAA@XZ"
// CHECK-SAME:        [ "funclet"(token %[[DPAD]]) ]
// CHECK:         call void @autortfm_end_mode(
// CHECK-SAME:        [ "funclet"(token %[[DPAD]]) ]
// CHECK:         cleanupret from %[[DPAD]] unwind to caller
extern "C" void NestedMarkerInCleanup()
{
    FScope Scope;
    OpenMayThrow();
}
