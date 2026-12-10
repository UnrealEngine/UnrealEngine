; Copyright Epic Games, Inc. All Rights Reserved.
; Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

; RUN: opt -passes=autortfm-instrumentation-early -S -o - %s | FileCheck %s %filecheck_options --check-prefixes=CHECK,EARLY
; RUN: opt -passes=autortfm-instrumentation-early,autortfm-instrumentation-late -S -o - %s | FileCheck %s %filecheck_options --check-prefixes=CHECK,LATE

; In the early instrumentation mode, a memory intrinsic of constant size in a
; closed variant is kept, and its destination is recorded ahead of it, so that it
; can still be lowered as the open variant's is. One of variable size becomes the
; runtime's equivalent. The late phase records each intrinsic once.

target triple = "x86_64-unknown-linux-gnu"

declare void @llvm.memcpy.p0.p0.i64(ptr, ptr, i64, i1)
declare void @llvm.memset.p0.i64(ptr, i8, i64, i1)

; CHECK-LABEL: define void @__RTFM.Copy16(
; CHECK:         call void @autortfm_record_write(ptr {{[^%]*}}%D, i64 16)
; CHECK-NOT:     autortfm_record_write
; EARLY:         call void @llvm.memcpy.p0.p0.i64(ptr %D, ptr %S, i64 16, i1 false), !autortfm.recorded
; LATE:          call void @llvm.memcpy.p0.p0.i64(ptr %D, ptr %S, i64 16, i1 false){{$}}
define void @Copy16(ptr %D, ptr %S) {
  call void @llvm.memcpy.p0.p0.i64(ptr %D, ptr %S, i64 16, i1 false)
  ret void
}

; CHECK-LABEL: define void @__RTFM.Set8(
; CHECK:         call void @autortfm_record_write_8(ptr {{[^%]*}}%D)
; CHECK-NOT:     autortfm_record_write
; CHECK:         call void @llvm.memset.p0.i64(ptr %D, i8 0, i64 8, i1 false)
define void @Set8(ptr %D) {
  call void @llvm.memset.p0.i64(ptr %D, i8 0, i64 8, i1 false)
  ret void
}

; CHECK-LABEL: define void @__RTFM.CopyN(
; CHECK-NOT:     llvm.memcpy
; CHECK:         call void @autortfm_memcpy(ptr %D, ptr {{[^%]*}}%S, i64 %N)
define void @CopyN(ptr %D, ptr %S, i64 %N) {
  call void @llvm.memcpy.p0.p0.i64(ptr %D, ptr %S, i64 %N, i1 false)
  ret void
}

; LATE-NOT: autortfm.recorded
