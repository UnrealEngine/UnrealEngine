; Copyright Epic Games, Inc. All Rights Reserved.
; Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
;
; Tests defensive handling of a sanitizer-disable handle that escapes
; (here, stored to memory). The structural disable -> enable_sanitizer
; pairing is broken because the enable's handle argument is loaded back
; from memory rather than originating from a direct
; disable_sanitizer call. PrepareBrackets's defensive check pins the
; bracket so the disable is not erased.
;
; RUN: opt -passes=autortfm-instrumentation -autortfm-force-sanitizer-enabled -S %s | FileCheck %s

target triple = "x86_64-unknown-linux-gnu"

declare ptr @autortfm_disable_sanitizer() nounwind willreturn memory(readwrite)
declare void @autortfm_enable_sanitizer(ptr) nounwind willreturn memory(readwrite)

; CHECK-LABEL: define void @EscapedHandle(
; CHECK:        %h = call ptr @autortfm_disable_sanitizer()
; CHECK:        store ptr %h
; CHECK:        load ptr
; CHECK:        call void @autortfm_enable_sanitizer(ptr
define void @EscapedHandle(ptr %p, ptr %slot) {
entry:
  %h = call ptr @autortfm_disable_sanitizer()
  store ptr %h, ptr %slot
  store i32 42, ptr %p
  %loaded = load ptr, ptr %slot
  call void @autortfm_enable_sanitizer(ptr %loaded)
  ret void
}
