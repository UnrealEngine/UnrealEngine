; Copyright Epic Games, Inc. All Rights Reserved.
; Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
;
; Tests that atomic instructions (cmpxchg, atomicrmw) inside a bracket
; do NOT pin it as live. They are statically suppressed by the visitor
; just like plain stores; their runtime execution is a single hardware
; instruction with no embedded sanitizer call.
;
; RUN: opt -passes=autortfm-instrumentation -autortfm-force-sanitizer-enabled -S %s | FileCheck %s

target triple = "x86_64-unknown-linux-gnu"

declare ptr @autortfm_disable_sanitizer() nounwind willreturn memory(readwrite)
declare void @autortfm_enable_sanitizer(ptr) nounwind willreturn memory(readwrite)

; CHECK-LABEL: define i32 @CmpXchgInsideBracket(
; CHECK-NOT:    call ptr @autortfm_disable_sanitizer()
; CHECK-NOT:    call void @autortfm_enable_sanitizer
; CHECK-NOT:    call void @autortfm_sanitizer_open_write
; CHECK:        cmpxchg
; CHECK:        ret
define i32 @CmpXchgInsideBracket(ptr %p) {
entry:
  %h = call ptr @autortfm_disable_sanitizer()
  %res = cmpxchg ptr %p, i32 0, i32 1 seq_cst seq_cst
  %old = extractvalue { i32, i1 } %res, 0
  call void @autortfm_enable_sanitizer(ptr %h)
  ret i32 %old
}

; CHECK-LABEL: define i32 @AtomicRMWInsideBracket(
; CHECK-NOT:    call ptr @autortfm_disable_sanitizer()
; CHECK-NOT:    call void @autortfm_enable_sanitizer
; CHECK-NOT:    call void @autortfm_sanitizer_open_write
; CHECK:        atomicrmw
; CHECK:        ret
define i32 @AtomicRMWInsideBracket(ptr %p) {
entry:
  %h = call ptr @autortfm_disable_sanitizer()
  %old = atomicrmw add ptr %p, i32 1 seq_cst
  call void @autortfm_enable_sanitizer(ptr %h)
  ret i32 %old
}
