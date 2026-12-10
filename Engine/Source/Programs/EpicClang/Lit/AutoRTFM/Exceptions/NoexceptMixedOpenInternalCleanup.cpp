// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fexceptions -Xclang -disable-llvm-passes %linux_x64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options --check-prefixes=CHECK,LINUX
// RUN: clang-cl %windows_options /EHsc -fautortfm /c -Xclang -disable-llvm-passes /Od -Xclang -emit-llvm /Fo%t_win.ll %s
// RUN: FileCheck %s %filecheck_options --input-file=%t_win.ll --check-prefixes=CHECK,WIN

// Tests that a noexcept caller invoking an internal-mode function gets
// a proper end_mode cleanup block on the invoke's unwind path, even
// though Clang's EHScopeStack silently demotes EH cleanups when the
// innermost EH scope is Terminate (per C++ [except.terminate]).
//
// LLVM passes are disabled so the per-invoke cleanup block emitted by
// the frontend is observable. At -O2, LLVM may aggressively merge or
// elide these blocks once it concludes the internal call can't unwind
// out of the noexcept function.

#include "AutoRTFM.h"

[[clang::autortfm(autortfm_mode_open)]] int OpenMayThrow();
[[clang::autortfm(autortfm_mode_internal)]] void InternalMayThrow();

// Not noexcept. The frontend emits a proper EHCleanup landing pad here
// for the open-mode begin_mode; the cleanup is preserved when this
// helper is inlined into TestFunc.
inline int CallOpen()
{
    return OpenMayThrow();
}

// CHECK-LABEL: define {{.*}} @TestFunc
//
// The direct internal-mode invoke in noexcept TestFunc must have a
// landingpad/cleanuppad on its unwind edge that runs end_mode(_, 4) and
// preserves the catch-all __clang_call_terminate handler.
//
// LINUX:               invoke void @{{.*}}InternalMayThrow
// LINUX:               landingpad { ptr, i32 }{{$}}
// LINUX-NEXT:                  catch ptr null
// LINUX:               call void @autortfm_end_mode({{.*}}, i32 4)
// LINUX:               call void @__clang_call_terminate(
//
// WIN:                 invoke void @{{.*}}InternalMayThrow
// WIN:                 cleanuppad
// WIN:                 call void @autortfm_end_mode({{.*}}, i32 4)
// WIN:                 cleanupret
extern "C" int TestFunc() noexcept
{
    int x = CallOpen();
    InternalMayThrow();
    return x;
}
