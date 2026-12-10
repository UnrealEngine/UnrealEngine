; Copyright Epic Games, Inc. All Rights Reserved.
; Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
;
; Stresses the defensive pin: one bracket arm has a live regular call
; and the other does not. Without the safety check, the visitor would
; mark only the live disable as used and erase the other one — but its
; handle is consumed by a phi feeding the shared enable_sanitizer, so
; eraseFromParent would replace the phi slot with undef and the live
; enable call would receive undef on that path at runtime. Both
; disables (and the shared enable) must be kept.
;
; RUN: opt -passes=autortfm-instrumentation -autortfm-force-sanitizer-enabled -S %s | FileCheck %s

target triple = "x86_64-unknown-linux-gnu"

declare ptr @autortfm_disable_sanitizer() nounwind willreturn memory(readwrite)
declare void @autortfm_enable_sanitizer(ptr) nounwind willreturn memory(readwrite)
declare void @ExternalCall()

; CHECK-LABEL: define void @PhiMergedEnableMixedLiveness(
; CHECK:        %h1 = call ptr @autortfm_disable_sanitizer()
; CHECK:        %h2 = call ptr @autortfm_disable_sanitizer()
; CHECK:        phi ptr
; CHECK:        call void @autortfm_enable_sanitizer(ptr
define void @PhiMergedEnableMixedLiveness(ptr %p, i1 %cond) {
entry:
  br i1 %cond, label %live, label %dead

live:
  %h1 = call ptr @autortfm_disable_sanitizer()
  call void @ExternalCall()
  br label %merge

dead:
  %h2 = call ptr @autortfm_disable_sanitizer()
  store i32 7, ptr %p
  br label %merge

merge:
  %h = phi ptr [ %h1, %live ], [ %h2, %dead ]
  call void @autortfm_enable_sanitizer(ptr %h)
  ret void
}
