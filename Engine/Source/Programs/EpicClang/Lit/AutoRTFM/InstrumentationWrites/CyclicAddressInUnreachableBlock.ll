; Copyright Epic Games, Inc. All Rights Reserved.
; Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

; RUN: opt -passes=autortfm-instrumentation -S -o - %s | FileCheck %s %filecheck_options

; An unreachable block may compute a store address from itself through
; ptrtoint, add and inttoptr, which the verifier allows there. The pass
; finishes on such a chain and records the store as a program write.

target triple = "x86_64-unknown-linux-gnu"

; CHECK-LABEL: define void @__RTFM.F(
; CHECK: call void @autortfm_record_write_8(ptr {{.*}}%p)
; CHECK-NEXT: store i64 0, ptr %p
define void @F(i64 %x) {
entry:
  ret void

dead:
  %a = ptrtoint ptr %p to i64
  %b = add i64 %a, %x
  %p = inttoptr i64 %b to ptr
  store i64 0, ptr %p
  ret void
}
