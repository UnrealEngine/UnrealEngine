; Copyright Epic Games, Inc. All Rights Reserved.
; Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

; RUN: opt -passes=autortfm-instrumentation -S -o - %s | FileCheck %s %filecheck_options

; Same-address writes of different sizes share an early recording of the largest
; write, and every original write remains in the closed variant.

target triple = "x86_64-unknown-linux-gnu"

; CHECK-LABEL: define void @__RTFM.WriteSizes(ptr %Address)
; CHECK-NOT: @autortfm_record_write
; CHECK: call void @autortfm_record_write_8(ptr readonly %Address)
; CHECK-NOT: @autortfm_record_write
; CHECK: store i8 1, ptr %Address
; CHECK-NOT: @autortfm_record_write
; CHECK: store i64 2, ptr %Address
; CHECK-NOT: @autortfm_record_write
; CHECK: store i32 3, ptr %Address
; CHECK-NOT: @autortfm_record_write
; CHECK: ret void
; CHECK-NEXT: }
define void @WriteSizes(ptr %Address) {
	store i8 1, ptr %Address, align 1
	store i64 2, ptr %Address, align 1
	store i32 3, ptr %Address, align 1
	ret void
}
