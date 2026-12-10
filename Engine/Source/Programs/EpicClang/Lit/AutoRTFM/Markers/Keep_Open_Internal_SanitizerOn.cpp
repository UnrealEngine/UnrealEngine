// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions -fsanitize=autortfm -Xclang -disable-llvm-passes %linux_x64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions -fsanitize=autortfm -Xclang -disable-llvm-passes %linux_aarch64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options

// Tests that the Clang frontend's call-site mode-marker emitter emits a
// begin_mode / end_mode pair around an open -> internal call when the AutoRTFM
// sanitizer is enabled (-fsanitize=autortfm).
//
// The marker is the only mechanism that lets OpenSanitizerVisitor
// recognise an inlined internal-mode body inside a non-internal caller
// as internal-mode (EmitSanitizerCalls leaves internal-mode bodies
// unbracketed). With the marker in place, ComputeInstructionModes
// classifies the inlined region as internal-mode, which is not in
// TargetModes={open, disable}, so no autortfm_sanitizer_open_write is
// emitted for any writes the inlined internal body performs.
//
// LLVM passes are disabled so the raw frontend IR is observable.

#include "AutoRTFM/Constants.h"

[[clang::autortfm(autortfm_mode_internal)]] void InternalCallee();

// CHECK-LABEL: define {{.*}} void @OpenCallerSanitizerOn()
// CHECK:         %[[SLOT:[a-z0-9.]+]] = alloca ptr
// CHECK:         %[[H:[a-z0-9.]+]] = call ptr @autortfm_begin_mode(i32 4)
// CHECK:         store ptr %[[H]], ptr %[[SLOT]]
// CHECK:         call void @{{.*}}InternalCallee
// CHECK:         %[[H2:[a-z0-9.]+]] = load ptr, ptr %[[SLOT]]
// CHECK:         call void @autortfm_end_mode(ptr %[[H2]], i32 4)
// CHECK:         ret
extern "C" [[clang::autortfm(autortfm_mode_open)]] void OpenCallerSanitizerOn()
{
    InternalCallee();
}
