; Copyright Epic Games, Inc. All Rights Reserved.
; Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

; RUN: opt -passes=mergeicmps -S -o - %s | FileCheck %s %filecheck_options

; A chain of equality comparisons over adjacent memory is left as separate
; comparisons when the module declares memcmp with a prototype that is not
; memcmp's, and the declaration is left as it is.

; CHECK-LABEL: define i1 @PairsAreEqual(
; CHECK-NOT: call
; CHECK: icmp eq i32 %A0, %B0
; CHECK-NOT: call
; CHECK: icmp eq i32 %A1, %B1
; CHECK-NOT: call
; CHECK: ret i1 %Result

; CHECK: declare void @memcmp()

target datalayout = "e-m:e-p270:32:32-p271:32:32-p272:64:64-i64:64-i128:128-f80:128-n8:16:32:64-S128"
target triple = "x86_64-unknown-linux-gnu"

define i1 @PairsAreEqual(ptr nocapture readonly dereferenceable(8) %A, ptr nocapture readonly dereferenceable(8) %B) nofree nosync {
entry:
  %A0 = load i32, ptr %A, align 4
  %B0 = load i32, ptr %B, align 4
  %Eq0 = icmp eq i32 %A0, %B0
  br i1 %Eq0, label %second, label %done

second:
  %A1Ptr = getelementptr inbounds i8, ptr %A, i64 4
  %B1Ptr = getelementptr inbounds i8, ptr %B, i64 4
  %A1 = load i32, ptr %A1Ptr, align 4
  %B1 = load i32, ptr %B1Ptr, align 4
  %Eq1 = icmp eq i32 %A1, %B1
  br label %done

done:
  %Result = phi i1 [ false, %entry ], [ %Eq1, %second ]
  ret i1 %Result
}

declare void @memcmp()
