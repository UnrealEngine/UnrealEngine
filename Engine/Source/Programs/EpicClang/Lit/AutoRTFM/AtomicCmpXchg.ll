; Copyright Epic Games, Inc. All Rights Reserved.
; Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
;
; Tests that an atomic cmpxchg instruction emits a call to autortfm_atomic_hazard
; when encountered in closed context.

; RUN: opt -passes=autortfm-instrumentation -S -o - %s | FileCheck %s %filecheck_options

target triple = "x86_64-unknown-linux-gnu"

; CHECK-LABEL: define i32 @__RTFM.AtomicCmpXchg(
; CHECK: call void @autortfm_atomic_hazard(ptr null)
define i32 @AtomicCmpXchg(ptr %Ptr, i32 %Expected, i32 %New) {
	%Result = cmpxchg ptr %Ptr, i32 %Expected, i32 %New seq_cst seq_cst
	%Old = extractvalue { i32, i1 } %Result, 0
	ret i32 %Old
}
