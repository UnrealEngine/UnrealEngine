// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fexceptions -Xclang -disable-llvm-passes %linux_x64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options --check-prefixes=CHECK,LINUX
// RUN: clang-cl %windows_options /EHsc -fautortfm /c -Xclang -disable-llvm-passes /Od -Xclang -emit-llvm /Fo%t_win.ll %s
// RUN: FileCheck %s %filecheck_options --input-file=%t_win.ll --check-prefixes=CHECK,WIN

// Tests that multiple sequential internal-mode invokes in a noexcept
// caller each get their own end_mode cleanup spliced onto the unwind
// edge by the frontend's noexcept fix-up.
//
// Each EmitCall pushes and pops its own AutoRTFM EHCleanup, but Clang's
// EHScopeStack silently demotes the cleanup whenever Terminate is the
// innermost EH scope (i.e. throughout the body of a noexcept function).
// The frontend's BeginCallSiteMarker/EndCallSiteMarker pair detects this
// demotion and manually emits a landingpad / cleanuppad block that runs
// end_mode before the noexcept catch-all terminate handler.
//
// LLVM passes are disabled so the per-invoke cleanup blocks emitted by
// the frontend are directly observable. (At -O2, LLVM aggressively
// merges and elides these once it concludes the internal calls cannot
// unwind out of the function)

#include "AutoRTFM.h"

[[clang::autortfm(autortfm_mode_internal)]] void InternalA();
[[clang::autortfm(autortfm_mode_internal)]] void InternalB();
[[clang::autortfm(autortfm_mode_internal)]] void InternalC();

// CHECK-LABEL: define {{.*}} @SequentialInternal
//
// Each internal invoke is followed by a dedicated cleanup block that
// runs end_mode(_, 4) before its catch-all noexcept terminate handler.
// The exact basic-block layout is opaque, but we should see three
// landingpad/cleanuppad + end_mode + terminate pairs.
//
// LINUX-COUNT-3:       invoke void @{{.*}}Internal
// LINUX:               landingpad { ptr, i32 }{{$}}
// LINUX-NEXT:                  catch ptr null
// LINUX:               call void @autortfm_end_mode({{.*}}, i32 4)
// LINUX:               call void @__clang_call_terminate(
// LINUX:               landingpad { ptr, i32 }{{$}}
// LINUX-NEXT:                  catch ptr null
// LINUX:               call void @autortfm_end_mode({{.*}}, i32 4)
// LINUX:               call void @__clang_call_terminate(
// LINUX:               landingpad { ptr, i32 }{{$}}
// LINUX-NEXT:                  catch ptr null
// LINUX:               call void @autortfm_end_mode({{.*}}, i32 4)
// LINUX:               call void @__clang_call_terminate(
//
// WIN-COUNT-3:         invoke void @{{.*}}Internal
// WIN:                 cleanuppad
// WIN:                 call void @autortfm_end_mode({{.*}}, i32 4)
// WIN:                 cleanupret
// WIN:                 cleanuppad
// WIN:                 call void @autortfm_end_mode({{.*}}, i32 4)
// WIN:                 cleanupret
// WIN:                 cleanuppad
// WIN:                 call void @autortfm_end_mode({{.*}}, i32 4)
// WIN:                 cleanupret
extern "C" void SequentialInternal() noexcept
{
    InternalA();
    InternalB();
    InternalC();
}
