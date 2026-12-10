; Copyright Epic Games, Inc. All Rights Reserved.
; Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
;
; Tests OpenSanitizerVisitor's handling of a simple structurally-paired
; sanitizer bracket (one disable_sanitizer at entry, one enable_sanitizer
; before exit). The bracket interior contains only a store, which the
; visitor statically suppresses, so the bracket has nothing to suspend at
; runtime and EraseUnusedBrackets erases it.
;
; RUN: opt -passes=autortfm-instrumentation -autortfm-force-sanitizer-enabled -S %s | FileCheck %s

target triple = "x86_64-unknown-linux-gnu"

declare ptr @autortfm_disable_sanitizer() nounwind willreturn memory(readwrite)
declare void @autortfm_enable_sanitizer(ptr) nounwind willreturn memory(readwrite)
declare void @autortfm_sanitizer_open_write(ptr, i64) nounwind

; CHECK-LABEL: define void @SimpleBracket(
; CHECK-NOT:    call ptr @autortfm_disable_sanitizer()
; CHECK-NOT:    call void @autortfm_enable_sanitizer
; CHECK-NOT:    call void @autortfm_sanitizer_open_write
; CHECK:        store i32 42
; CHECK:        ret
define void @SimpleBracket(ptr %p) {
entry:
  %h = call ptr @autortfm_disable_sanitizer()
  store i32 42, ptr %p
  call void @autortfm_enable_sanitizer(ptr %h)
  ret void
}
