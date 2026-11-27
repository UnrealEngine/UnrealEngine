; Copyright Epic Games, Inc. All Rights Reserved.

; RUN: opt -passes=autortfm-instrumentation -autortfm-hoist-context=function -S -o - %s | FileCheck %s %filecheck_options
; RUN: opt -passes=autortfm-instrumentation -autortfm-hoist-context=block -S -o - %s | FileCheck %s %filecheck_options
; RUN: opt -passes=autortfm-instrumentation -autortfm-hoist-context=run -S -o - %s | FileCheck %s %filecheck_options

; Under a ThinLTO pre-link the instrumentation runs before coroutines are split.
; A coroutine may suspend between a context fetch and a barrier, and resume on
; another thread or in a later transaction, so its barriers each fetch the
; context. A plain function with the same body shares one fetch.

target triple = "x86_64-unknown-linux-gnu"

declare void @Suspend()

; CHECK-LABEL: define void @__RTFM.Coroutine(
; CHECK-NOT:     autortfm_get_context
; CHECK-NOT:     _ctx(
; CHECK:         call void @autortfm_record_write_4(ptr {{[^%]*}}%P)
; CHECK-NEXT:    store i32 1, ptr %P
; CHECK-NOT:     autortfm_get_context
; CHECK-NOT:     _ctx(
; CHECK:         call void @autortfm_record_write_8(ptr {{[^%]*}}%Q)
; CHECK-NEXT:    store i64 2, ptr %Q
; CHECK:         ret void
define void @Coroutine(ptr %P, ptr %Q) presplitcoroutine {
  store i32 1, ptr %P
  store i64 2, ptr %Q
  call void @Suspend()
  ret void
}

; CHECK-LABEL: define void @__RTFM.Plain(
; CHECK:         %[[CTX:[0-9a-zA-Z_.]+]] = call ptr @autortfm_get_context()
; CHECK:         call void @autortfm_record_write_4_ctx(ptr %[[CTX]], ptr {{[^%]*}}%P)
; CHECK:         call void @autortfm_record_write_8_ctx(ptr %[[CTX]], ptr {{[^%]*}}%Q)
; CHECK:         ret void
define void @Plain(ptr %P, ptr %Q) {
  store i32 1, ptr %P
  store i64 2, ptr %Q
  call void @Suspend()
  ret void
}
