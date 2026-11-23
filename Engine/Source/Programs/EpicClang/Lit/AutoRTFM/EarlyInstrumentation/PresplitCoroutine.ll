; Copyright Epic Games, Inc. All Rights Reserved.

; RUN: opt -passes=autortfm-instrumentation-early -S -o - %s | FileCheck %s %filecheck_options

; Before a coroutine is split, a write to one of its allocas is recorded in its
; closed variant, since the alloca may become part of the coroutine frame. A
; write to an alloca of any other function is not recorded.

target triple = "x86_64-unknown-linux-gnu"

declare void @Escape(ptr)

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
