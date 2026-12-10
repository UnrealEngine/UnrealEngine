; Copyright Epic Games, Inc. All Rights Reserved.
; Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
;
; Tests redundant-nested-bracket elision: an outer bracket whose interior
; is fully covered by a nested inner bracket adds no extra suppression
; and is dropped, while the inner bracket is kept because it contains a
; live regular call. The "innermost only" usage marking in
; PrepareBrackets is what enables the outer bracket to be elided here.
;
; RUN: opt -passes=autortfm-instrumentation -autortfm-force-sanitizer-enabled -S %s | FileCheck %s

target triple = "x86_64-unknown-linux-gnu"

declare ptr @autortfm_disable_sanitizer() nounwind willreturn memory(readwrite)
declare void @autortfm_enable_sanitizer(ptr) nounwind willreturn memory(readwrite)
declare void @ExternalCall()

; CHECK-LABEL: define void @NestedRedundant(
; CHECK:        [[INNER:%[0-9a-zA-Z_.]+]] = call ptr @autortfm_disable_sanitizer()
; CHECK-NEXT:   call void @ExternalCall()
; CHECK-NEXT:   call void @autortfm_enable_sanitizer(ptr [[INNER]])
; CHECK-NOT:    call ptr @autortfm_disable_sanitizer()
; CHECK-NOT:    call void @autortfm_enable_sanitizer
; CHECK:        ret
define void @NestedRedundant() {
entry:
  %outer = call ptr @autortfm_disable_sanitizer()
  %inner = call ptr @autortfm_disable_sanitizer()
  call void @ExternalCall()
  call void @autortfm_enable_sanitizer(ptr %inner)
  call void @autortfm_enable_sanitizer(ptr %outer)
  ret void
}
