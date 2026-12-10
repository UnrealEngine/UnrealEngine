; Copyright Epic Games, Inc. All Rights Reserved.
; Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

; RUN: opt -autortfm-verify -passes=autortfm-instrumentation -S -o - %s | FileCheck %s %filecheck_options --check-prefixes=CHECK,LOOKUP
; RUN: opt -autortfm-verify -autortfm-closed-static-linkage -passes=autortfm-instrumentation -S -o - %s | FileCheck %s %filecheck_options --check-prefixes=CHECK,STATIC

; Eligible closed definitions receive optsize and retain inherited attributes.
; Open definitions, trampolines, declarations, lookup wrappers and optdebug
; remain unchanged.

; CHECK-DAG: define void @Normal() #[[PLAIN:[0-9]+]]
; CHECK-DAG: define void @__RTFM.Normal() #[[SIZE:[0-9]+]]
; CHECK-DAG: define void @Sized() #[[SIZE]]
; CHECK-DAG: define void @__RTFM.Sized() #[[SIZE]]
; CHECK-DAG: define void @Inline() #[[INLINE:[0-9]+]]
; CHECK-DAG: define void @__RTFM.Inline() #[[INLINE_SIZE:[0-9]+]]
; CHECK-DAG: define void @Debug() #[[DEBUG:[0-9]+]]
; CHECK-DAG: define void @__RTFM.Debug() #[[DEBUG]]
; CHECK-DAG: define void @Open() #[[OPEN:[0-9]+]]
; CHECK-DAG: define void @__RTFM.Open() #[[OPEN]]
; CHECK-DAG: declare void @Declared() #[[PLAIN]]
; STATIC-DAG: declare void @__RTFM.Declared() #[[PLAIN]]
; LOOKUP-DAG: define linkonce_odr {{[^@]*}}ptr @"__RTFM.$lookup.Declared"() unnamed_addr comdat {
; CHECK-DAG: attributes #[[PLAIN]] = { noinline }
; CHECK-DAG: attributes #[[SIZE]] = { noinline optsize }
; CHECK-DAG: attributes #[[INLINE]] = { alwaysinline }
; CHECK-DAG: attributes #[[INLINE_SIZE]] = { alwaysinline optsize }
; CHECK-DAG: attributes #[[DEBUG]] = { optdebug }
; CHECK-DAG: attributes #[[OPEN]] = { noinline autortfm(3) }

define void @Normal() noinline {
  call void @Declared()
  ret void
}

define void @Sized() noinline optsize {
  ret void
}

define void @Inline() alwaysinline {
  ret void
}

define void @Debug() optdebug {
  ret void
}

define void @Open() autortfm(3) noinline {
  ret void
}

declare void @Declared() noinline
