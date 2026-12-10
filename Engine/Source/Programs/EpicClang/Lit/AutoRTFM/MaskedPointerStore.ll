; Copyright Epic Games, Inc. All Rights Reserved.
; Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

; RUN: opt -passes=autortfm-instrumentation -S -o - %s | FileCheck %s %filecheck_options

; Masked pointer-vector stores in closed variants record eight bytes per lane
; on x86-64 and retain the original masked store.

target datalayout = "e-p:64:64"
target triple = "x86_64-unknown-linux-gnu"

declare void @llvm.masked.store.v2p0.p0(<2 x ptr>, ptr, i32 immarg, <2 x i1>)

; CHECK-LABEL: define void @__RTFM.MaskedPointerStore(
; CHECK: call void @autortfm_record_masked_write(ptr{{[^,]*}}, i64 %{{[^,]+}}, i32 2, i32 8)
; CHECK: call void @llvm.masked.store.{{[^ (]+}}(<2 x ptr>
; CHECK: ret void
; CHECK-NEXT: }
define void @MaskedPointerStore(ptr %Dst, <2 x ptr> %Value, <2 x i1> %Mask) {
	call void @llvm.masked.store.v2p0.p0(<2 x ptr> %Value, ptr %Dst, i32 8, <2 x i1> %Mask)
	ret void
}
