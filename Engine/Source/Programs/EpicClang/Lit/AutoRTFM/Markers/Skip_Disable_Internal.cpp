// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions -Xclang -disable-llvm-passes %linux_x64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions -Xclang -disable-llvm-passes %linux_aarch64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options

// Tests that the Clang frontend's call-site mode-marker emitter does NOT
// emit a begin_mode / end_mode pair around a disable -> internal call
// when the AutoRTFM sanitizer is OFF. The sanitizer-ON variant is in
// Keep_Disable_Internal_SanitizerOn.cpp: the marker exists purely so
// OpenSanitizerVisitor can recognise inlined internal-mode regions
// (which keeps autortfm_sanitizer_open_write from being emitted for
// their writes). With the sanitizer off, OpenSanitizerVisitor does not
// run, so the marker is unused and we elide it.
//
// LLVM passes are disabled so the raw frontend IR is observable.

#include "AutoRTFM/Constants.h"

[[clang::autortfm(autortfm_mode_internal)]] void InternalCallee();

// CHECK-LABEL: define {{.*}} void @DisableCaller()
// CHECK-NOT:     autortfm_begin_mode
// CHECK:         call void @{{.*}}InternalCallee
// CHECK-NOT:     autortfm_end_mode
// CHECK:         ret
extern "C" [[clang::autortfm(autortfm_mode_disable)]] void DisableCaller()
{
    InternalCallee();
}
