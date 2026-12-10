// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions -Xclang -disable-llvm-passes %linux_x64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions -Xclang -disable-llvm-passes %linux_aarch64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options

// Tests that the Clang frontend's call-site mode-marker emitter does NOT
// emit a begin_mode / end_mode pair around a disable -> open call. Mode
// markers are only emitted for enable callers (E -> O / E -> I); D -> O
// is skipped because (a) the trampoline carries its own MaybeThrow when
// the open body is reached through it, and (b) when the open body is
// inlined past the trampoline into a closed clone, the outer
// disable/internal/open markers (if any) provide all the mode
// information needed.
//
// LLVM passes are disabled so the raw frontend IR is observable.

#include "AutoRTFM/Constants.h"

[[clang::autortfm(autortfm_mode_open)]] void OpenCallee();

// CHECK-LABEL: define {{.*}} void @DisableCaller()
// CHECK-NOT:     autortfm_begin_mode
// CHECK:         call void @{{.*}}OpenCallee
// CHECK-NOT:     autortfm_end_mode
// CHECK:         ret
extern "C" [[clang::autortfm(autortfm_mode_disable)]] void DisableCaller()
{
    OpenCallee();
}
