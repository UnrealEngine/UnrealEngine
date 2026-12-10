; Copyright Epic Games, Inc. All Rights Reserved.
; Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

; RUN: opt -autortfm-verify -passes=autortfm-instrumentation -S -o - %s | FileCheck %s %filecheck_options

; Checks that closed variants retain ODR linkage so the linker can coalesce
; them, while linkage classes that require a per-module definition remain
; internal. ODR sources deliberately have no COMDAT, so each closed variant
; must create its own group. Existing source COMDATs remain distinct from the
; generated clone's group.

; CHECK: $__RTFM.LinkOnce = comdat any
; CHECK: $ExistingComdat = comdat any
; CHECK: $__RTFM.ExistingComdat = comdat any
; CHECK-LABEL: define linkonce_odr void @LinkOnce()
; CHECK-LABEL: define linkonce_odr hidden void @__RTFM.LinkOnce()
; CHECK-SAME:  #[[SIZE:[0-9]+]] comdat {
; CHECK-LABEL: define linkonce_odr void @ExistingComdat() comdat {{.*}}{
; CHECK-LABEL: define linkonce_odr hidden void @__RTFM.ExistingComdat()
; CHECK-SAME:  #[[SIZE]] comdat {
; CHECK-LABEL: define weak_odr void @Weak()
; CHECK-LABEL: define weak_odr hidden void @__RTFM.Weak()
; CHECK-SAME:  #[[SIZE]] comdat {
; CHECK-LABEL: define internal void @Internal()
; CHECK-LABEL: define internal void @__RTFM.Internal()
; CHECK-SAME:  #[[SIZE]] {
; CHECK-LABEL: define available_externally void @AvailableExternally()
; CHECK-LABEL: define internal void @__RTFM.AvailableExternally()
; CHECK-SAME:  #[[SIZE]] {
; CHECK-LABEL: define void @External()
; CHECK-LABEL: define void @__RTFM.External()
; CHECK-SAME:  #[[SIZE]] {
; CHECK: attributes #[[SIZE]] = { optsize }

define linkonce_odr void @LinkOnce() {
  ret void
}

$ExistingComdat = comdat any

define linkonce_odr void @ExistingComdat() comdat {
  ret void
}

define weak_odr void @Weak() {
  ret void
}

define internal void @Internal() {
  ret void
}

define available_externally void @AvailableExternally() {
  ret void
}

define void @External() {
  ret void
}

define void @Caller() {
  call void @LinkOnce()
  call void @ExistingComdat()
  call void @Weak()
  call void @Internal()
  call void @AvailableExternally()
  call void @External()
  ret void
}
