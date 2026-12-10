; Copyright Epic Games, Inc. All Rights Reserved.
; Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
;
; Tests that LLVM atomic memory intrinsics (memcpy / memmove / memset
; element-unordered-atomic) emit a call to autortfm_atomic_hazard when
; encountered in closed context.

; RUN: opt -passes=autortfm-instrumentation -S -o - %s | FileCheck %s %filecheck_options

target triple = "x86_64-unknown-linux-gnu"

declare void @llvm.memcpy.element.unordered.atomic.p0.p0.i64(ptr noalias nocapture writeonly, ptr noalias nocapture readonly, i64, i32 immarg)
declare void @llvm.memmove.element.unordered.atomic.p0.p0.i64(ptr noalias nocapture writeonly, ptr noalias nocapture readonly, i64, i32 immarg)
declare void @llvm.memset.element.unordered.atomic.p0.i64(ptr nocapture writeonly, i8, i64, i32 immarg)

; CHECK-LABEL: define void @__RTFM.AtomicMemcpy(
; CHECK: call void @autortfm_atomic_hazard(ptr null)
define void @AtomicMemcpy(ptr %Dst, ptr %Src) {
	call void @llvm.memcpy.element.unordered.atomic.p0.p0.i64(ptr align 4 %Dst, ptr align 4 %Src, i64 16, i32 4)
	ret void
}

; CHECK-LABEL: define void @__RTFM.AtomicMemmove(
; CHECK: call void @autortfm_atomic_hazard(ptr null)
define void @AtomicMemmove(ptr %Dst, ptr %Src) {
	call void @llvm.memmove.element.unordered.atomic.p0.p0.i64(ptr align 4 %Dst, ptr align 4 %Src, i64 16, i32 4)
	ret void
}

; CHECK-LABEL: define void @__RTFM.AtomicMemset(
; CHECK: call void @autortfm_atomic_hazard(ptr null)
define void @AtomicMemset(ptr %Dst) {
	call void @llvm.memset.element.unordered.atomic.p0.i64(ptr align 4 %Dst, i8 0, i64 16, i32 4)
	ret void
}
