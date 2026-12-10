; Copyright Epic Games, Inc. All Rights Reserved.
; Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

; RUN: opt -passes=autortfm-instrumentation-late -S -o - %s | FileCheck %s %filecheck_options --implicit-check-not=autortfm.closed --implicit-check-not=autortfm-closed

; The late phase of the early instrumentation mode finishes the closed variants
; from what the early phase recorded in the module. Each open function with a
; closed variant gets the magic prefix that refers to it, in place of the
; placeholder. A closed variant whose open function is gone still runs in closed
; context, so its return from open code still propagates an abort. A memory
; intrinsic that optimization created in closed code is recorded. A closed
; variant that nothing can reach is deleted, and one that can be reached through
; its open function's address is kept.

target triple = "x86_64-unknown-linux-gnu"

declare void @llvm.memcpy.p0.p0.i64(ptr, ptr, i64, i1)
declare ptr @autortfm_begin_mode(i32)
declare void @autortfm_end_mode(ptr, i32)
declare void @External()

@Pointer = global ptr @Reachable

; CHECK-LABEL: define void @Copy(
; CHECK-SAME:    prefix i64 add (i64 sub (i64 ptrtoint (ptr @__RTFM.Copy to i64), i64 ptrtoint (ptr @Copy to i64))
; CHECK-NOT:     autortfm_record_write
; CHECK:         call void @llvm.memcpy
define void @Copy(ptr %D, ptr %S) prefix i64 ptrtoint (ptr @__RTFM.Copy to i64) !autortfm.closed !0 {
  call void @llvm.memcpy.p0.p0.i64(ptr %D, ptr %S, i64 32, i1 false)
  ret void
}

; CHECK-LABEL: define void @__RTFM.Copy(
; CHECK:         call void @autortfm_record_write(ptr {{[^%]*}}%D, i64 32)
; CHECK-NEXT:    call void @llvm.memcpy.p0.p0.i64(ptr %D, ptr %S, i64 32, i1 false)
define void @__RTFM.Copy(ptr %D, ptr %S) #0 {
  call void @llvm.memcpy.p0.p0.i64(ptr %D, ptr %S, i64 32, i1 false)
  ret void
}

; CHECK-LABEL: define internal void @__RTFM.Orphan(
; CHECK:         call void @External()
; CHECK-NEXT:    call void @autortfm_maybe_throw()
define internal void @__RTFM.Orphan() #0 {
  %Handle = call ptr @autortfm_begin_mode(i32 3)
  call void @External()
  call void @autortfm_end_mode(ptr %Handle, i32 3)
  ret void
}

define void @UsesOrphan() {
  call void @__RTFM.Orphan()
  ret void
}

; CHECK-NOT: define internal void @__RTFM.Unreachable(
define internal void @Unreachable() prefix i64 ptrtoint (ptr @__RTFM.Unreachable to i64) !autortfm.closed !1 {
  ret void
}

define internal void @__RTFM.Unreachable() #0 {
  ret void
}

; CHECK-LABEL: define internal void @__RTFM.Reachable(
define internal void @Reachable() prefix i64 ptrtoint (ptr @__RTFM.Reachable to i64) !autortfm.closed !2 {
  ret void
}

define internal void @__RTFM.Reachable() #0 {
  ret void
}

attributes #0 = { "autortfm-closed"="instrumented" }

!0 = !{ptr @__RTFM.Copy}
!1 = !{ptr @__RTFM.Unreachable}
!2 = !{ptr @__RTFM.Reachable}
