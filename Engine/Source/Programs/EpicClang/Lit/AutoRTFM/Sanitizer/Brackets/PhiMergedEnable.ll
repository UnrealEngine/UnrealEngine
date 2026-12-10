; Copyright Epic Games, Inc. All Rights Reserved.
; Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
;
; Tests defensive handling of optimizer tail-merging that collapses
; multiple enable_sanitizer calls into one whose handle argument is a
; phi over several disable_sanitizer values. The strict 1:1
; stack-based pairing in PrepareBrackets cannot match every (disable,
; enable) edge in this shape, so blindly erasing an unused disable
; would RAUW its handle slot in the phi to undef and feed undef into
; the live enable_sanitizer call at runtime.
;
; PrepareBrackets's defensive check pins every disable whose handle
; flows into a non-direct enable use (here, a phi). Even though the
; bracket interiors look "dead" (only stores), no bracket is erased.
;
; RUN: opt -passes=autortfm-instrumentation -autortfm-force-sanitizer-enabled -S %s | FileCheck %s

target triple = "x86_64-unknown-linux-gnu"

declare ptr @autortfm_disable_sanitizer() nounwind willreturn memory(readwrite)
declare void @autortfm_enable_sanitizer(ptr) nounwind willreturn memory(readwrite)

; CHECK-LABEL: define void @PhiMergedEnable(
; CHECK:        %h1 = call ptr @autortfm_disable_sanitizer()
; CHECK:        %h2 = call ptr @autortfm_disable_sanitizer()
; CHECK:        phi ptr
; CHECK:        call void @autortfm_enable_sanitizer(ptr
define void @PhiMergedEnable(ptr %p, i1 %cond) {
entry:
  br i1 %cond, label %a, label %b

a:
  %h1 = call ptr @autortfm_disable_sanitizer()
  store i32 1, ptr %p
  br label %merge

b:
  %h2 = call ptr @autortfm_disable_sanitizer()
  store i32 2, ptr %p
  br label %merge

merge:
  %h = phi ptr [ %h1, %a ], [ %h2, %b ]
  call void @autortfm_enable_sanitizer(ptr %h)
  ret void
}
