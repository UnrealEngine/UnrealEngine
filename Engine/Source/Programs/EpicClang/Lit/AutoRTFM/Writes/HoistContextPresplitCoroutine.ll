; Copyright Epic Games, Inc. All Rights Reserved.
; Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

; RUN: opt -passes=autortfm-instrumentation -S -o - %s | FileCheck %s %filecheck_options

; A coroutine that has not been split yet keeps the context-free barriers. A
; plain function with the same body shares one context fetch.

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
