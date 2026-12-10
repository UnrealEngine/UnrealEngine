; Copyright Epic Games, Inc. All Rights Reserved.
; Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
;
; Tests one disable_sanitizer paired with multiple enable_sanitizer calls
; (one per exit terminator) — the structurally-paired multi-exit pattern
; that EmitSanitizerCalls produces for functions with several rets. With
; no live content inside the bracket, every (disable, enable) pair is
; erased.
;
; RUN: opt -passes=autortfm-instrumentation -autortfm-force-sanitizer-enabled -S %s | FileCheck %s

target triple = "x86_64-unknown-linux-gnu"

declare ptr @autortfm_disable_sanitizer() nounwind willreturn memory(readwrite)
declare void @autortfm_enable_sanitizer(ptr) nounwind willreturn memory(readwrite)
declare void @autortfm_sanitizer_open_write(ptr, i64) nounwind

; CHECK-LABEL: define void @MultiExit(
; CHECK-NOT:    call ptr @autortfm_disable_sanitizer()
; CHECK-NOT:    call void @autortfm_enable_sanitizer
; CHECK:        }
define void @MultiExit(ptr %p, i1 %cond) {
entry:
  %h = call ptr @autortfm_disable_sanitizer()
  br i1 %cond, label %a, label %b

a:
  store i32 1, ptr %p
  call void @autortfm_enable_sanitizer(ptr %h)
  ret void

b:
  store i32 2, ptr %p
  call void @autortfm_enable_sanitizer(ptr %h)
  ret void
}
