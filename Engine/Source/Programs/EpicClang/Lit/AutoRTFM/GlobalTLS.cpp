// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ %linux_x64_options -fautortfm -fno-exceptions -S -emit-llvm -O0 -o %t_linux_o0.ll %s
// RUN: FileCheck %s %filecheck_options --implicit-check-not=autortfm_begin_mode --implicit-check-not=autortfm_end_mode --input-file=%t_linux_o0.ll --check-prefix=LINUX
// RUN: clang++ %linux_x64_options -fautortfm -fno-exceptions -S -emit-llvm -O2 -o %t_linux_o2.ll %s
// RUN: FileCheck %s %filecheck_options --implicit-check-not=autortfm_begin_mode --implicit-check-not=autortfm_end_mode --input-file=%t_linux_o2.ll --check-prefix=LINUX
// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /Od /Fo%t_win_o0.ll %s
// RUN: FileCheck %s %filecheck_options --implicit-check-not=autortfm_begin_mode --implicit-check-not=autortfm_end_mode --input-file=%t_win_o0.ll --check-prefix=WINDOWS
// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /O2 /Fo%t_win_o2.ll %s
// RUN: FileCheck %s %filecheck_options --implicit-check-not=autortfm_begin_mode --implicit-check-not=autortfm_end_mode --input-file=%t_win_o2.ll --check-prefix=WINDOWS

// Dynamic TLS initialization is open.  In particular, the local accessor's
// guard protocol must not be transactionally recorded, its constructor and
// destructor registration run open, and a following write is still closed and
// instrumented. Namespace TLS covers ordinary, weak/inline, and template
// variables; Windows is permitted to initialize namespace TLS eagerly.

#include "AutoRTFM.h"

extern "C" int DynamicValue();

struct AUTORTFM_DISABLE TLSObject {
  TLSObject() : Value(DynamicValue()) {}
  ~TLSObject() { (void)DynamicValue(); }
  int Value;
};

thread_local TLSObject NamespaceTLS;
inline thread_local TLSObject WeakNamespaceTLS;

template <typename T>
struct Holder {
  static thread_local TLSObject Value;
};
template <typename T>
thread_local TLSObject Holder<T>::Value;

[[clang::noinline]] TLSObject &GetLocalTLS() {
  static thread_local TLSObject LocalTLS;
  return LocalTLS;
}

// The local initializer contains the constructor and TLS-dtor registration in
// an open region, so DynamicValue remains a direct call rather than a CRT
// lookup wrapper. The store after it is ordinary closed instrumentation.
// LINUX-LABEL: @__RTFM._Z{{.*}}GetLocalTLS
// LINUX-NOT: __RTFM.$lookup
// LINUX: call void @autortfm_pre_static_local_initializer()
// A disabled constructor called by this enabled TLS initializer is exempt from
// the enabled-to-disabled validator. Its inlined body remains in the open
// initializer region and must not request a closed clone.
// LINUX-NOT: __RTFM.$lookup
// LINUX: call i32 @__cxa_thread_atexit
// LINUX: call void @autortfm_post_static_local_initializer()
// LINUX-LABEL: @__RTFM._Z{{.*}}ClosedTLS
// LINUX: @__RTFM._Z{{.*}}GetLocalTLS
// LINUX: call void @autortfm_record_write_4
int ClosedTLS() {
  TLSObject &Local = GetLocalTLS();
  ++Local.Value;
  return Local.Value;
}

// Namespace TLS uses the ABI dispatcher rather than a nested per-variable
// mode region.
// LINUX-LABEL: @_Z{{.*}}UseNamespaceTLS

int UseNamespaceTLS() {
  return NamespaceTLS.Value + WeakNamespaceTLS.Value + Holder<int>::Value.Value;
}

// Namespace TLS uses the ABI dispatcher, not per-variable nested mode regions.
// At -O2 its dispatcher may be inlined into the accessors.
// WINDOWS: define
