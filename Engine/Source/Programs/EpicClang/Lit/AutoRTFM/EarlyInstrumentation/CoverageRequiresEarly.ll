; Copyright Epic Games, Inc. All Rights Reserved.

; RUN: not opt -passes=autortfm-instrumentation -autortfm-coverage -disable-output %s 2>&1 | FileCheck %s %filecheck_options

; Coverage is only recorded in the early instrumentation mode, and asking for it
; from the instrumentation that runs after optimization is an error.

; CHECK: error: -autortfm-coverage requires the early instrumentation mode

target triple = "x86_64-unknown-linux-gnu"

define void @Function() {
  ret void
}
