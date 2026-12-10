; Copyright Epic Games, Inc. All Rights Reserved.
; Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

; RUN: opt -passes=autortfm-instrumentation -S -o - %s | FileCheck %s %filecheck_options

; An EpicTSAN atomic store callback performs the store on behalf of the closed
; code, so closed code records a write of the stored value's size before calling
; it. Unlike the other atomic operations the store is not a transactional
; hazard, and the callback is called directly rather than through a lookup.

target triple = "x86_64-unknown-linux-gnu"

declare void @__Instrument_AtomicStore_int8(ptr, i8, i8)
declare void @__Instrument_AtomicStore_int16(ptr, i16, i8)
declare void @__Instrument_AtomicStore_int32(ptr, i32, i8)
declare void @__Instrument_AtomicStore_int64(ptr, i64, i8)
declare i32 @__Instrument_AtomicLoad_int32(ptr, i8)

; CHECK-LABEL: define void @__RTFM.AtomicStore8(
; CHECK-NOT: @autortfm_atomic_hazard
; CHECK-NOT: @autortfm_llvm_fail
; CHECK: call void @autortfm_record_write(ptr readonly %Ptr, i64 1)
; CHECK: call void @__Instrument_AtomicStore_int8(ptr %Ptr, i8 %Value, i8 5)
define void @AtomicStore8(ptr %Ptr, i8 %Value) {
	call void @__Instrument_AtomicStore_int8(ptr %Ptr, i8 %Value, i8 5)
	ret void
}

; CHECK-LABEL: define void @__RTFM.AtomicStore16(
; CHECK-NOT: @autortfm_atomic_hazard
; CHECK-NOT: @autortfm_llvm_fail
; CHECK: call void @autortfm_record_write(ptr readonly %Ptr, i64 2)
; CHECK: call void @__Instrument_AtomicStore_int16(ptr %Ptr, i16 %Value, i8 5)
define void @AtomicStore16(ptr %Ptr, i16 %Value) {
	call void @__Instrument_AtomicStore_int16(ptr %Ptr, i16 %Value, i8 5)
	ret void
}

; CHECK-LABEL: define void @__RTFM.AtomicStore32(
; CHECK-NOT: @autortfm_atomic_hazard
; CHECK-NOT: @autortfm_llvm_fail
; CHECK: call void @autortfm_record_write(ptr readonly %Ptr, i64 4)
; CHECK: call void @__Instrument_AtomicStore_int32(ptr %Ptr, i32 %Value, i8 5)
define void @AtomicStore32(ptr %Ptr, i32 %Value) {
	call void @__Instrument_AtomicStore_int32(ptr %Ptr, i32 %Value, i8 5)
	ret void
}

; CHECK-LABEL: define void @__RTFM.AtomicStore64(
; CHECK-NOT: @autortfm_atomic_hazard
; CHECK-NOT: @autortfm_llvm_fail
; CHECK: call void @autortfm_record_write(ptr readonly %Ptr, i64 8)
; CHECK: call void @__Instrument_AtomicStore_int64(ptr %Ptr, i64 %Value, i8 5)
define void @AtomicStore64(ptr %Ptr, i64 %Value) {
	call void @__Instrument_AtomicStore_int64(ptr %Ptr, i64 %Value, i8 5)
	ret void
}

; An atomic load writes nothing, so it records nothing.
; CHECK-LABEL: define i32 @__RTFM.AtomicLoad(
; CHECK-NOT: @autortfm_record_write
; CHECK: ret i32
define i32 @AtomicLoad(ptr %Ptr) {
	%Value = call i32 @__Instrument_AtomicLoad_int32(ptr %Ptr, i8 2)
	ret i32 %Value
}
