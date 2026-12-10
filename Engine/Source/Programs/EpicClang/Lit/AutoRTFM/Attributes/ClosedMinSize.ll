; Copyright Epic Games, Inc. All Rights Reserved.
; Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

; RUN: opt -autortfm-verify -passes=autortfm-instrumentation -S -o - %s | FileCheck %s %filecheck_options

; Both definitions retain inherited minsize and noinline without redundant
; optsize. Their identical attributes share one attribute group.

; CHECK-DAG: define void @Tiny() #[[ATTRS:[0-9]+]]
; CHECK-DAG: define void @__RTFM.Tiny() #[[ATTRS]]
; CHECK: attributes #[[ATTRS]] = { minsize noinline }

define void @Tiny() minsize noinline {
  ret void
}
