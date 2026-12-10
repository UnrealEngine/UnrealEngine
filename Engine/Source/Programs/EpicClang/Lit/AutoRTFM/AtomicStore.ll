; Copyright Epic Games, Inc. All Rights Reserved.
; Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

; RUN: opt -passes=autortfm-instrumentation -S -o - %s | FileCheck %s %filecheck_options

target triple = "aarch64-unknown-linux-gnueabi"

; CHECK: define dso_local void @__RTFM.SomeFunction(ptr %Ptr, i32 %Value)
; TODO: The following load atomic should fail, but we've disabled it for now (#JIRA SOL-5884)
; CHECK-NOT: call void @autortfm_llvm_fail(ptr null)
; CHECK-NOT: call void @autortfm_atomic_hazard(ptr null)
define dso_local void @SomeFunction(ptr %Ptr, i32 %Value) {
	store atomic i32 %Value, ptr %Ptr unordered, align 4
	ret void
}
