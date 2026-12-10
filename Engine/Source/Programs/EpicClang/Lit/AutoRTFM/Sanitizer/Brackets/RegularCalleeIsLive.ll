; Copyright Epic Games, Inc. All Rights Reserved.
; Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
;
; Sanity check: a direct call to a regular (non-no_sanitize,
; non-internal) callee inside a bracket DOES pin the bracket as live —
; the callee body may execute autortfm_sanitizer_open_write at runtime
; and the bracket is the mechanism that suspends those calls.
;
; RUN: opt -passes=autortfm-instrumentation -autortfm-force-sanitizer-enabled -S %s | FileCheck %s

target triple = "x86_64-unknown-linux-gnu"

declare ptr @autortfm_disable_sanitizer() nounwind willreturn memory(readwrite)
declare void @autortfm_enable_sanitizer(ptr) nounwind willreturn memory(readwrite)
declare void @RegularCallee()

; CHECK-LABEL: define void @CallRegular(
; CHECK:        [[H:%[0-9a-zA-Z_.]+]] = call ptr @autortfm_disable_sanitizer()
; CHECK:        call void @RegularCallee()
; CHECK:        call void @autortfm_enable_sanitizer(ptr [[H]])
; CHECK:        ret
define void @CallRegular() {
entry:
  %h = call ptr @autortfm_disable_sanitizer()
  call void @RegularCallee()
  call void @autortfm_enable_sanitizer(ptr %h)
  ret void
}

; CHECK-LABEL: define void @CallIndirect(
; CHECK:        [[H2:%[0-9a-zA-Z_.]+]] = call ptr @autortfm_disable_sanitizer()
; CHECK:        call void %callee
; CHECK:        call void @autortfm_enable_sanitizer(ptr [[H2]])
; CHECK:        ret
define void @CallIndirect(ptr %callee) {
entry:
  %h = call ptr @autortfm_disable_sanitizer()
  call void %callee()
  call void @autortfm_enable_sanitizer(ptr %h)
  ret void
}
