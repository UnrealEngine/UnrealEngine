; Copyright Epic Games, Inc. All Rights Reserved.
; Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

; RUN: opt -passes=autortfm-instrumentation-early -S -o - %s | FileCheck %s %filecheck_options

; Before a coroutine is split, a write to one of its allocas is recorded in its
; closed variant, since the alloca may become part of the coroutine frame. A
; write to memory the coroutine allocated is recorded too, since the coroutine
; may suspend after allocating it and resume in a later transaction. Neither
; write is recorded in any other function. A coroutine also keeps the recording
; of a write that an earlier recording dominates, because the two may be
; separated by a suspension.

target triple = "x86_64-unknown-linux-gnu"

declare void @Escape(ptr)
declare void @Suspend()
declare noalias nonnull ptr @_Znwm(i64) allockind("alloc,uninitialized") allocsize(0) "alloc-family"="_Znwm"

; CHECK-LABEL: define void @__RTFM.Coroutine(
; CHECK:         call void @autortfm_record_write_4(ptr {{[^%]*}}%Local)
; CHECK-NEXT:    store i32 1, ptr %Local
define void @Coroutine() presplitcoroutine {
  %Local = alloca i32
  call void @Escape(ptr %Local)
  store i32 1, ptr %Local
  call void @Escape(ptr %Local)
  ret void
}

; CHECK-LABEL: define void @__RTFM.Plain(
; CHECK-NOT:     autortfm_record_write
; CHECK:         store i32 1, ptr %Local
define void @Plain() {
  %Local = alloca i32
  call void @Escape(ptr %Local)
  store i32 1, ptr %Local
  call void @Escape(ptr %Local)
  ret void
}

; CHECK-LABEL: define void @__RTFM.CoroutineAllocation(
; CHECK:         call void @autortfm_record_write_4(ptr {{[^%]*}}%Heap)
; CHECK-NEXT:    store i32 1, ptr %Heap
; CHECK:         call void @autortfm_memset(ptr %Heap, i8 0, i64 %Size)
define void @CoroutineAllocation(i64 %Size) presplitcoroutine {
  %Heap = call noalias nonnull ptr @_Znwm(i64 %Size) #0
  call void @Escape(ptr %Heap)
  store i32 1, ptr %Heap
  call void @llvm.memset.p0.i64(ptr %Heap, i8 0, i64 %Size, i1 false)
  call void @Escape(ptr %Heap)
  ret void
}

; CHECK-LABEL: define void @__RTFM.PlainAllocation(
; CHECK-NOT:     autortfm_record_write
; CHECK-NOT:     autortfm_memset
; CHECK:         store i32 1, ptr %Heap
; CHECK:         call void @llvm.memset.p0.i64(ptr %Heap, i8 0, i64 %Size, i1 false)
define void @PlainAllocation(i64 %Size) {
  %Heap = call noalias nonnull ptr @_Znwm(i64 %Size) #0
  call void @Escape(ptr %Heap)
  store i32 1, ptr %Heap
  call void @llvm.memset.p0.i64(ptr %Heap, i8 0, i64 %Size, i1 false)
  call void @Escape(ptr %Heap)
  ret void
}

; CHECK-LABEL: define void @__RTFM.CoroutineRepeatedWrite(
; CHECK:         call void @autortfm_record_write_4(ptr {{[^%]*}}%P)
; CHECK-NEXT:    store i32 1, ptr %P
; CHECK:         call void @autortfm_record_write_4(ptr {{[^%]*}}%P)
; CHECK-NEXT:    store i32 2, ptr %P
define void @CoroutineRepeatedWrite(ptr %P) presplitcoroutine {
  store i32 1, ptr %P
  call void @Suspend()
  store i32 2, ptr %P
  ret void
}

; CHECK-LABEL: define void @__RTFM.PlainRepeatedWrite(
; CHECK:         call void @autortfm_record_write_4(ptr {{[^%]*}}%P)
; CHECK-NEXT:    store i32 1, ptr %P
; CHECK-NOT:     autortfm_record_write
; CHECK:         store i32 2, ptr %P
define void @PlainRepeatedWrite(ptr %P) {
  store i32 1, ptr %P
  call void @Suspend()
  store i32 2, ptr %P
  ret void
}

attributes #0 = { builtin allocsize(0) }
