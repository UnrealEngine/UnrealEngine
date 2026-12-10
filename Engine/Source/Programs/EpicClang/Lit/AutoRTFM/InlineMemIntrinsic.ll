; Copyright Epic Games, Inc. All Rights Reserved.
; Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

; RUN: opt -passes=autortfm-instrumentation -S -o - %s | FileCheck %s %filecheck_options

; Inline memory operations in closed variants use transactional calls with the
; original pointers, fill value and length.

target triple = "x86_64-unknown-linux-gnu"

declare void @llvm.memcpy.inline.p0.p0.i64(ptr noalias writeonly, ptr noalias readonly, i64 immarg, i1 immarg)
declare void @llvm.memset.inline.p0.i64(ptr writeonly, i8, i64 immarg, i1 immarg)

; CHECK-LABEL: define void @__RTFM.InlineMemcpy(ptr %Dst, ptr %Src)
; CHECK-NOT: call void @llvm.memcpy.inline
; CHECK: call void @autortfm_memcpy(ptr %Dst, ptr readonly %Src, i64 16)
; CHECK-NOT: call void @llvm.memcpy.inline
; CHECK: ret void
; CHECK-NEXT: }
define void @InlineMemcpy(ptr %Dst, ptr %Src) {
	call void @llvm.memcpy.inline.p0.p0.i64(ptr %Dst, ptr %Src, i64 16, i1 false)
	ret void
}

; CHECK-LABEL: define void @__RTFM.InlineMemset(ptr %Dst)
; CHECK-NOT: call void @llvm.memset.inline
; CHECK: call void @autortfm_memset(ptr %Dst, i8 42, i64 16)
; CHECK-NOT: call void @llvm.memset.inline
; CHECK: ret void
; CHECK-NEXT: }
define void @InlineMemset(ptr %Dst) {
	call void @llvm.memset.inline.p0.i64(ptr %Dst, i8 42, i64 16, i1 false)
	ret void
}
