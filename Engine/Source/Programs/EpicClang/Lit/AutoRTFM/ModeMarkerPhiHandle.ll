; Copyright Epic Games, Inc. All Rights Reserved.
; Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

; Tests that when LLVM optimization creates a PHI node for the handle returned
; by autortfm_begin_mode (because two paths with different begin_mode calls
; converge at a merge point), the mode stack analysis matches end_mode by the
; explicit mode argument (second parameter), not by handle identity.

; RUN: opt -passes=autortfm-instrumentation -S -o - %s | FileCheck %s %filecheck_options

target triple = "x86_64-unknown-linux-gnu"

declare ptr @autortfm_begin_mode(i32) nounwind willreturn memory(readwrite)
declare void @autortfm_end_mode(ptr, i32) nounwind willreturn memory(readwrite)

; Simple diamond: two different begin_mode calls on different paths merge via
; a PHI, and end_mode uses the PHI.  The mode stacks at the merge point have
; the same mode sequence (disable_no_sanitize) but different handles.

; CHECK: define {{.*}} @__RTFM.DiamondPhiHandle
define void @DiamondPhiHandle(i1 %cond, ptr %p) {
entry:
  br i1 %cond, label %path_a, label %path_b

path_a:
  %ha = call ptr @autortfm_begin_mode(i32 2)
  store i8 1, ptr %p, align 1
  br label %merge

path_b:
  %hb = call ptr @autortfm_begin_mode(i32 2)
  store i8 2, ptr %p, align 1
  br label %merge

merge:
  %h = phi ptr [ %ha, %path_a ], [ %hb, %path_b ]
  call void @autortfm_end_mode(ptr %h, i32 2)
  ret void
}

; Loop with early exit: first-iteration and loop-body begin_mode calls produce
; different handles that converge at the "found" block.  This mirrors a
; hash-set probe pattern where PHI handles naturally arise.

; CHECK: define {{.*}} @__RTFM.LoopProbePhiHandle
define void @LoopProbePhiHandle(ptr %slots, i64 %key, i32 %n) {
entry:
  br label %first_probe

first_probe:
  %h0 = call ptr @autortfm_begin_mode(i32 1)
  %v0 = load i64, ptr %slots, align 8
  %empty0 = icmp eq i64 %v0, 0
  br i1 %empty0, label %found, label %check_match0

check_match0:
  %match0 = icmp eq i64 %v0, %key
  call void @autortfm_end_mode(ptr %h0, i32 1)
  br i1 %match0, label %already_present, label %loop

loop:
  %i = phi i64 [ 1, %check_match0 ], [ %i.next, %loop_continue ]
  %h1 = call ptr @autortfm_begin_mode(i32 1)
  %slot = getelementptr i64, ptr %slots, i64 %i
  %v = load i64, ptr %slot, align 8
  %empty = icmp eq i64 %v, 0
  br i1 %empty, label %found, label %check_match

check_match:
  %match = icmp eq i64 %v, %key
  call void @autortfm_end_mode(ptr %h1, i32 1)
  br i1 %match, label %already_present, label %loop_continue

loop_continue:
  %i.next = add i64 %i, 1
  br label %loop

found:
  ; PHI merges handles from first_probe (%h0) and loop body (%h1).
  %hf = phi ptr [ %h0, %first_probe ], [ %h1, %loop ]
  call void @autortfm_end_mode(ptr %hf, i32 1)
  ret void

already_present:
  ret void
}
