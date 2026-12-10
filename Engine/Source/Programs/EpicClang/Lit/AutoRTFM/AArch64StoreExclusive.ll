; Copyright Epic Games, Inc. All Rights Reserved.
; Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
;
; Tests that AArch64 store-exclusive intrinsics (stxr / stlxr / stxp / stlxp)
; emit a call to autortfm_atomic_hazard when encountered in closed context.

; RUN: opt -passes=autortfm-instrumentation -S -o - %s | FileCheck %s %filecheck_options

target triple = "aarch64-unknown-linux-gnueabi"

declare i32 @llvm.aarch64.stxr(i64, ptr)
declare i32 @llvm.aarch64.stlxr(i64, ptr)
declare i32 @llvm.aarch64.stxp(i64, i64, ptr)
declare i32 @llvm.aarch64.stlxp(i64, i64, ptr)

; CHECK-LABEL: define i32 @__RTFM.StoreExclusive(
; CHECK: call void @autortfm_atomic_hazard(ptr null)
define i32 @StoreExclusive(ptr %Ptr, i64 %Val) {
	%Result = call i32 @llvm.aarch64.stxr(i64 %Val, ptr elementtype(i64) %Ptr)
	ret i32 %Result
}

; CHECK-LABEL: define i32 @__RTFM.StoreReleaseExclusive(
; CHECK: call void @autortfm_atomic_hazard(ptr null)
define i32 @StoreReleaseExclusive(ptr %Ptr, i64 %Val) {
	%Result = call i32 @llvm.aarch64.stlxr(i64 %Val, ptr elementtype(i64) %Ptr)
	ret i32 %Result
}

; CHECK-LABEL: define i32 @__RTFM.StoreExclusivePaired(
; CHECK: call void @autortfm_atomic_hazard(ptr null)
define i32 @StoreExclusivePaired(ptr %Ptr, i64 %Val1, i64 %Val2) {
	%Result = call i32 @llvm.aarch64.stxp(i64 %Val1, i64 %Val2, ptr elementtype(i64) %Ptr)
	ret i32 %Result
}

; CHECK-LABEL: define i32 @__RTFM.StoreReleaseExclusivePaired(
; CHECK: call void @autortfm_atomic_hazard(ptr null)
define i32 @StoreReleaseExclusivePaired(ptr %Ptr, i64 %Val1, i64 %Val2) {
	%Result = call i32 @llvm.aarch64.stlxp(i64 %Val1, i64 %Val2, ptr elementtype(i64) %Ptr)
	ret i32 %Result
}
