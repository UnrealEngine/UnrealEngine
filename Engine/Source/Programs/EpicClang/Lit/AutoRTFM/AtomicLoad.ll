; Copyright Epic Games, Inc. All Rights Reserved.

; RUN: opt -passes=autortfm-instrumentation -S -o - %s | FileCheck %s %filecheck_options

target triple = "aarch64-unknown-linux-gnueabi"

; CHECK: define i32 @__RTFM.SomeFunction(ptr %Ptr)
; TODO: The following load atomic should fail, but we've disabled it for now (#JIRA SOL-5884)
; CHECK-NOT: call void @autortfm_llvm_fail(ptr null)
; CHECK-NOT: call void @autortfm_atomic_hazard(ptr null)
define i32 @SomeFunction(ptr %Ptr) {
	%Value = load atomic i32, ptr %Ptr unordered, align 4
	ret i32 %Value
}
