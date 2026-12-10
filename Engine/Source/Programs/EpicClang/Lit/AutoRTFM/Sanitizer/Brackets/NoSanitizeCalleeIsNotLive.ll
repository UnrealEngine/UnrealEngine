; Copyright Epic Games, Inc. All Rights Reserved.
; Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
;
; Tests that calls to AutoRTFMNoSanitize callees do NOT pin a bracket as
; live: the callee carries its own EmitSanitizerCalls bracket and
; suppresses its own open_write emissions, so the outer bracket adds no
; runtime suspension. With only no_sanitize callees inside, the outer
; bracket is erased.
;
; RUN: opt -passes=autortfm-instrumentation -autortfm-force-sanitizer-enabled -S %s | FileCheck %s

target triple = "x86_64-unknown-linux-gnu"

declare ptr @autortfm_disable_sanitizer() nounwind willreturn memory(readwrite)
declare void @autortfm_enable_sanitizer(ptr) nounwind willreturn memory(readwrite)
declare void @NoSanCallee() autortfm_no_sanitize

; CHECK-LABEL: define void @CallNoSanitizeOnly(
; CHECK-NOT:    call ptr @autortfm_disable_sanitizer()
; CHECK-NOT:    call void @autortfm_enable_sanitizer
; CHECK:        call void @NoSanCallee()
; CHECK:        ret
define void @CallNoSanitizeOnly() {
entry:
  %h = call ptr @autortfm_disable_sanitizer()
  call void @NoSanCallee()
  call void @autortfm_enable_sanitizer(ptr %h)
  ret void
}
