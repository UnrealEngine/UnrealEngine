; Copyright Epic Games, Inc. All Rights Reserved.
; Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

; RUN: opt %s -o %t.bc
; RUN: echo // > %t.cpp
; RUN: clang -cc1 -triple x86_64-pc-windows-msvc -fepictsan -emit-llvm -mlink-bitcode-file %t.bc -o - -x c++ %t.cpp | FileCheck %s %filecheck_options --implicit-check-not="load ptr, ptr null"

; Compare-exchange passes the expected value in a writable slot, even when the
; expected pointer is null. Atomic pointer loads, stores and exchanges preserve
; the pointer bits across the integer callback interface.

target datalayout = "e-m:w-p270:32:32-p271:32:32-p272:64:64-i64:64-i128:128-f80:128-n8:16:32:64-S128"
target triple = "x86_64-pc-windows-msvc"

define { ptr, i1 } @ComparePointer(ptr %Address, ptr %Desired) {
; CHECK-LABEL: define { ptr, i1 } @ComparePointer(
; CHECK: [[Expected:%[^ ]+]] = alloca ptr
; CHECK: store ptr null, ptr [[Expected]],
; CHECK: call i64 @__Instrument_AtomicCompareExchange_int64(ptr %Address, ptr [[Expected]], i64
; CHECK: ret { ptr, i1 }
  %Result = cmpxchg ptr %Address, ptr null, ptr %Desired acq_rel acquire
  ret { ptr, i1 } %Result
}

define { i32, i1 } @CompareInteger(ptr %Address, i32 %Expected, i32 %Desired) {
; CHECK-LABEL: define { i32, i1 } @CompareInteger(
; CHECK: [[ExpectedSlot:%[^ ]+]] = alloca i32
; CHECK: store i32 %Expected, ptr [[ExpectedSlot]],
; CHECK: call i32 @__Instrument_AtomicCompareExchange_int32(ptr %Address, ptr [[ExpectedSlot]], i32 %Desired,
; CHECK: ret { i32, i1 }
  %Result = cmpxchg ptr %Address, i32 %Expected, i32 %Desired acq_rel acquire
  ret { i32, i1 } %Result
}

define ptr @LoadPointer(ptr %Address) {
; CHECK-LABEL: define ptr @LoadPointer(
; CHECK: [[Loaded:%[^ ]+]] = call i64 @__Instrument_AtomicLoad_int64(ptr %Address,
; CHECK: [[Pointer:%[^ ]+]] = inttoptr i64 [[Loaded]] to ptr
; CHECK: ret ptr [[Pointer]]
  %Result = load atomic ptr, ptr %Address acquire, align 8
  ret ptr %Result
}

define void @StorePointer(ptr %Address, ptr %Desired) {
; CHECK-LABEL: define void @StorePointer(
; CHECK: [[Bits:%[^ ]+]] = ptrtoint ptr %Desired to i64
; CHECK: call void @__Instrument_AtomicStore_int64(ptr %Address, i64 [[Bits]],
; CHECK: ret void
  store atomic ptr %Desired, ptr %Address release, align 8
  ret void
}

define ptr @ExchangePointer(ptr %Address, ptr %Desired) {
; CHECK-LABEL: define ptr @ExchangePointer(
; CHECK: [[NewBits:%[^ ]+]] = ptrtoint ptr %Desired to i64
; CHECK: [[OldBits:%[^ ]+]] = call i64 @__Instrument_AtomicExchange_int64(ptr %Address, i64 [[NewBits]],
; CHECK: [[OldPointer:%[^ ]+]] = inttoptr i64 [[OldBits]] to ptr
; CHECK: ret ptr [[OldPointer]]
  %Result = atomicrmw xchg ptr %Address, ptr %Desired acq_rel
  ret ptr %Result
}
