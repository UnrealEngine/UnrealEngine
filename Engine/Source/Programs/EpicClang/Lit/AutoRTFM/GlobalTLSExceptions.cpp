// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ %linux_x64_options -fautortfm -fexceptions -Xclang -disable-llvm-passes -S -emit-llvm -O0 -o %t.ll %s
// RUN: FileCheck %s %filecheck_options --input-file=%t.ll --check-prefix=LINUX
// RUN: clang-cl %windows_options -fautortfm /EHsc -Xclang -disable-llvm-passes /c -Xclang -emit-llvm /Od /Fo%t_win.ll %s
// RUN: FileCheck %s %filecheck_options --input-file=%t_win.ll --check-prefix=WINDOWS
// RUN: clang++ %linux_x64_options -fautortfm -fexceptions -S -emit-llvm -O0 -o %t_final.ll %s
// RUN: FileCheck %s %filecheck_options --implicit-check-not=autortfm_begin_mode --implicit-check-not=autortfm_end_mode --input-file=%t_final.ll --check-prefix=LINUX-FINAL
// RUN: clang-cl %windows_options -fautortfm /EHsc /c -Xclang -emit-llvm /Od /Fo%t_win_final.ll %s
// RUN: FileCheck %s %filecheck_options --implicit-check-not=autortfm_begin_mode --implicit-check-not=autortfm_end_mode --input-file=%t_win_final.ll --check-prefix=WINDOWS-FINAL

// Check raw frontend IR because the instrumentation pass intentionally strips
// mode markers. Each TLS function must retain its own initializer hooks. The
// noexcept function initializes a throwing type, so its TLS ABI open bracket
// must still be popped on the catch-all terminate unwind edge. The final-IR
// runs verify both that this handler survives marker conversion and that the
// complete AutoRTFM pipeline removes all mode markers.

#include "AutoRTFM.h"

extern "C" void MayThrow();

struct ThrowingTLS {
  ThrowingTLS() { MayThrow(); }
  ~ThrowingTLS() {}
};

// LINUX-FINAL-LABEL: define {{.*}} @_Z14GetThrowingTLSv(
// LINUX-FINAL-LABEL: define {{.*}} @_Z14GetNoexceptTLSv(
// WINDOWS-FINAL-LABEL: define {{.*}} @"?GetThrowingTLS@@
// WINDOWS-FINAL-LABEL: define {{.*}} @"?GetNoexceptTLS@@

// LINUX-LABEL: define {{.*}} @_Z14GetThrowingTLSv(
// LINUX:       call ptr @autortfm_begin_mode(i32 3)
// LINUX:       call void @autortfm_pre_static_local_initializer()
// LINUX:       invoke void @_ZN11ThrowingTLSC{{[12]}}Ev
// LINUX:       call void @autortfm_post_static_local_initializer()
// LINUX:       call void @autortfm_end_mode(
// LINUX:       landingpad
// LINUX:       call void @autortfm_post_static_local_initializer()
// LINUX:       call void @autortfm_end_mode(
// WINDOWS-LABEL: define {{.*}} @"?GetThrowingTLS@@
// WINDOWS:       call ptr @autortfm_begin_mode(i32 3)
// WINDOWS:       call void @autortfm_pre_static_local_initializer()
// WINDOWS:       invoke noundef ptr @"??0ThrowingTLS@@
// WINDOWS:       call void @autortfm_post_static_local_initializer()
// WINDOWS:       call void @autortfm_end_mode(
// WINDOWS:       cleanuppad within none []
// WINDOWS:       call void @autortfm_post_static_local_initializer()
// WINDOWS:       call void @autortfm_end_mode(
// WINDOWS-SAME:  [ "funclet"(
// WINDOWS:       cleanupret
[[clang::noinline]] ThrowingTLS &GetThrowingTLS() {
  static thread_local ThrowingTLS Value;
  return Value;
}

// LINUX-LABEL: define {{.*}} @_Z14GetNoexceptTLSv(
// LINUX:       call ptr @autortfm_begin_mode(i32 3)
// LINUX:       call void @autortfm_pre_static_local_initializer()
// LINUX:       invoke void @_ZN11ThrowingTLSC{{[12]}}Ev
// LINUX:       call void @autortfm_post_static_local_initializer()
// LINUX:       call void @autortfm_end_mode(
// LINUX:       landingpad { ptr, i32 }
// LINUX-NEXT:    catch ptr null
// LINUX:         call void @autortfm_end_mode(
// LINUX:         call void @__clang_call_terminate(
// LINUX-NOT:     resume
// LINUX-FINAL-LABEL: define {{.*}} @__RTFM._Z14GetNoexceptTLSv(
// LINUX-FINAL:       landingpad { ptr, i32 }
// LINUX-FINAL-NEXT:  catch ptr null
// LINUX-FINAL:       call void @{{.*__clang_call_terminate}}(
// LINUX-FINAL-NOT:   resume
// WINDOWS-LABEL: define {{.*}} @"?GetNoexceptTLS@@
// WINDOWS:       call ptr @autortfm_begin_mode(i32 3)
// WINDOWS:       call void @autortfm_pre_static_local_initializer()
// WINDOWS:       invoke noundef ptr @"??0ThrowingTLS@@
// WINDOWS:       call void @autortfm_post_static_local_initializer()
// WINDOWS:       call void @autortfm_end_mode(
// WINDOWS:       cleanuppad within none []
// WINDOWS:       call void @autortfm_end_mode(
// WINDOWS-SAME:  [ "funclet"(
// WINDOWS:       cleanupret
[[clang::noinline]] ThrowingTLS &GetNoexceptTLS() noexcept {
  static thread_local ThrowingTLS Value;
  return Value;
}

