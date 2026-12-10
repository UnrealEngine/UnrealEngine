// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fexceptions -Xclang -disable-llvm-passes %linux_x64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options --check-prefixes=CHECK,LINUX
// RUN: clang-cl %windows_options /EHsc -fautortfm /c -Xclang -disable-llvm-passes /Od -Xclang -emit-llvm /Fo%t_win.ll %s
// RUN: FileCheck %s %filecheck_options --input-file=%t_win.ll --check-prefixes=CHECK,WIN

// Tests that a `static <object> <name> = ...;` declaration inside a
// noexcept function body (e.g. a destructor, which is implicitly
// noexcept in C++11+) compiles without mode-stack mismatch errors,
// even when the static's constructor can throw.
//
// `BeginStaticInitMarker` pushes an EHCleanup that runs end_mode(open)
// on the unwind path of the init body. In noexcept context Clang
// silently demotes that cleanup (per [except.terminate]), so any
// invoke inside the init body (typically the constructor call)
// unwinds straight to the noexcept terminate landing pad with no
// end_mode, breaking the mode-stack balance the walker expects.
//
// To avoid this, the frontend scans the basic blocks emitted between
// BeginStaticInitMarker and EndStaticInitMarker for invokes whose unwind dest
// doesn't carry an end_mode, and splices a manual landingpad / cleanuppad block
// running end_mode before the original noexcept terminate handler onto each.
//
// LLVM passes are disabled so the per-invoke cleanup block emitted by
// the frontend is observable.

#include "AutoRTFM.h"

struct FThrowingCtor
{
    FThrowingCtor(const char* s);  // may throw
};

struct FInitializer
{
    // Implicitly noexcept.
    ~FInitializer();
};

// The constructor invoke inside the static-init body must have a
// landingpad/cleanuppad on its unwind edge that runs end_mode(_, 3)
// (mode 3 = open) before the catch-all terminate handler.
//
// CHECK:               call ptr @autortfm_begin_mode(i32 3)
// CHECK:               invoke {{.*}}FThrowingCtor
//
// LINUX:               landingpad { ptr, i32 }{{$}}
// LINUX-NEXT:                  catch ptr null
// LINUX:               call void @autortfm_end_mode({{.*}}, i32 3)
// LINUX:               call void @__clang_call_terminate(
//
// WIN:                 cleanuppad
// WIN:                 call void @autortfm_end_mode({{.*}}, i32 3)
// WIN:                 cleanupret
FInitializer::~FInitializer()
{
    static FThrowingCtor NAME("Visibility");
}
