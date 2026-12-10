// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions -Xclang -disable-llvm-passes %linux_x64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions -Xclang -disable-llvm-passes %linux_aarch64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options

// Tests that the Clang frontend's call-site mode-marker emitter emits a
// begin_mode / end_mode pair around an enable -> open call. The marker carries
// MaybeThrow for the O -> E transition when O is inlined into the closed clone
// of E (bypassing the trampoline), and tells ClosedInstrumentationVisitor to
// skip the inlined O body.
//
// We disable LLVM passes so the raw frontend IR is observable.

#include "AutoRTFM/Constants.h"

[[clang::autortfm(autortfm_mode_open)]] void OpenCallee();

// The frontend emits:
//   * an alloca for the begin_mode handle (so unwind cleanup can reload it),
//   * a call to autortfm_begin_mode(mode),
//   * a store of the returned handle into the alloca,
//   * the actual call,
//   * a reload of the handle from the alloca,
//   * a call to autortfm_end_mode(handle, mode).
//
// CHECK-LABEL: define {{.*}} void @EnableCaller()
// CHECK:         %[[SLOT:[a-z0-9.]+]] = alloca ptr
// CHECK:         %[[H:[a-z0-9.]+]] = call ptr @autortfm_begin_mode(i32 3)
// CHECK:         store ptr %[[H]], ptr %[[SLOT]]
// CHECK:         call void @{{.*}}OpenCallee
// CHECK:         %[[H2:[a-z0-9.]+]] = load ptr, ptr %[[SLOT]]
// CHECK:         call void @autortfm_end_mode(ptr %[[H2]], i32 3)
// CHECK:         ret
extern "C" void EnableCaller()
{
    OpenCallee();
}
