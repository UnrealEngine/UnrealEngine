; Copyright Epic Games, Inc. All Rights Reserved.
; Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
;
; Tests that intrinsic calls (memcpy, memset, etc.) inside a bracket
; do NOT pin it as live. The visitor's static instrumentation for
; memintrinsics is suppressed when they sit inside a bracket (see
; visit(Instruction&)), and the runtime lowering of these intrinsics
; (inline ops, libc calls, hardware instructions) does not contain
; autortfm_sanitizer_open_write. The bracket adds no runtime
; suspension and is erased.
;
; RUN: opt -passes=autortfm-instrumentation -autortfm-force-sanitizer-enabled -S %s | FileCheck %s

target triple = "x86_64-unknown-linux-gnu"

declare ptr @autortfm_disable_sanitizer() nounwind willreturn memory(readwrite)
declare void @autortfm_enable_sanitizer(ptr) nounwind willreturn memory(readwrite)
declare void @llvm.memcpy.p0.p0.i64(ptr noalias writeonly captures(none), ptr noalias readonly captures(none), i64, i1 immarg)
declare void @llvm.memset.p0.i64(ptr writeonly captures(none), i8, i64, i1 immarg)

; CHECK-LABEL: define void @MemcpyInsideBracket(
; CHECK-NOT:    call ptr @autortfm_disable_sanitizer()
; CHECK-NOT:    call void @autortfm_enable_sanitizer
; CHECK-NOT:    call void @autortfm_sanitizer_open_write
; CHECK:        ret
define void @MemcpyInsideBracket(ptr %dst, ptr %src) {
entry:
  %h = call ptr @autortfm_disable_sanitizer()
  call void @llvm.memcpy.p0.p0.i64(ptr %dst, ptr %src, i64 64, i1 false)
  call void @autortfm_enable_sanitizer(ptr %h)
  ret void
}

; CHECK-LABEL: define void @MemsetInsideBracket(
; CHECK-NOT:    call ptr @autortfm_disable_sanitizer()
; CHECK-NOT:    call void @autortfm_enable_sanitizer
; CHECK-NOT:    call void @autortfm_sanitizer_open_write
; CHECK:        ret
define void @MemsetInsideBracket(ptr %dst) {
entry:
  %h = call ptr @autortfm_disable_sanitizer()
  call void @llvm.memset.p0.i64(ptr %dst, i8 0, i64 64, i1 false)
  call void @autortfm_enable_sanitizer(ptr %h)
  ret void
}
