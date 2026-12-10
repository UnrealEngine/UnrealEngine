; Copyright Epic Games, Inc. All Rights Reserved.
; Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
;
; Tests that an atomic read-modify-write instruction emits a call to
; autortfm_atomic_hazard when encountered in closed context.

; RUN: opt -passes=autortfm-instrumentation -S -o - %s | FileCheck %s %filecheck_options

target triple = "x86_64-unknown-linux-gnu"

; CHECK-LABEL: define i32 @__RTFM.AtomicRMWAdd(
; CHECK: call void @autortfm_atomic_hazard(ptr null)
define i32 @AtomicRMWAdd(ptr %Ptr, i32 %Val) {
	%Old = atomicrmw add ptr %Ptr, i32 %Val seq_cst
	ret i32 %Old
}

; CHECK-LABEL: define i32 @__RTFM.AtomicRMWXchg(
; CHECK: call void @autortfm_atomic_hazard(ptr null)
define i32 @AtomicRMWXchg(ptr %Ptr, i32 %Val) {
	%Old = atomicrmw xchg ptr %Ptr, i32 %Val seq_cst
	ret i32 %Old
}
