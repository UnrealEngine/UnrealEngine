; Copyright Epic Games, Inc. All Rights Reserved.
; Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
;
; Tests that calls to internal-mode callees do NOT pin a bracket as
; live: an internal-mode callee body emits no
; autortfm_sanitizer_open_write calls (it is visited with BaseMode=internal,
; so ComputeInstructionModes returns no instructions to instrument), and
; EmitSanitizerCalls deliberately leaves internal-mode bodies unbracketed.
; The outer bracket therefore has nothing to suspend at runtime for an internal
; callee, and with only internal callees inside, it is erased.
;
; RUN: opt -passes=autortfm-instrumentation -autortfm-force-sanitizer-enabled -S %s | FileCheck %s

target triple = "x86_64-unknown-linux-gnu"

declare ptr @autortfm_disable_sanitizer() nounwind willreturn memory(readwrite)
declare void @autortfm_enable_sanitizer(ptr) nounwind willreturn memory(readwrite)
declare void @InternalCallee() autortfm(4)             ; internal

; CHECK-LABEL: define void @CallInternalOnly(
; CHECK-NOT:    call ptr @autortfm_disable_sanitizer()
; CHECK-NOT:    call void @autortfm_enable_sanitizer
; CHECK:        call void @InternalCallee()
; CHECK:        ret
define void @CallInternalOnly() {
entry:
  %h = call ptr @autortfm_disable_sanitizer()
  call void @InternalCallee()
  call void @autortfm_enable_sanitizer(ptr %h)
  ret void
}
