; Copyright Epic Games, Inc. All Rights Reserved.

; RUN: opt -autortfm-verify -passes=autortfm-instrumentation -S -o - %s | FileCheck %s %filecheck_options

; A closed definition retains inherited minsize alongside optsize, while its
; original definition keeps only its inherited attributes.

; CHECK-DAG: define void @Tiny() #[[OPEN:[0-9]+]]
; CHECK-DAG: define void @__RTFM.Tiny() #[[CLOSED:[0-9]+]]
; CHECK-DAG: attributes #[[OPEN]] = { minsize noinline }
; CHECK-DAG: attributes #[[CLOSED]] = { minsize noinline optsize }

define void @Tiny() minsize noinline {
  ret void
}
