// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -DCHECK_X64 -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options --check-prefixes "CHECK,X64"
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -DCHECK_AARCH64 -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options --check-prefixes "CHECK,AARCH64"

#include "AutoRTFM.h"
#ifdef CHECK_X64
#include <emmintrin.h>
#endif

// CHECK: define dso_local void @__RTFM.AsmEmpty
// CHECK-NOT: call void @autortfm_llvm_fail
// CHECK: tail call void asm sideeffect ""
extern "C" void AsmEmpty()
{
	// This is what MSVC's intrinsic __nop becomes on Clang.
	__asm__ volatile("");
}

// CHECK: define dso_local void @__RTFM.AsmNop
// CHECK-NOT: call void @autortfm_llvm_fail
// CHECK: tail call void asm sideeffect "nop"
extern "C" void AsmNop()
{
	// This is what MSVC's intrinsic __nop becomes on Clang.
	__asm__ volatile("nop");
}

// CHECK: define dso_local void @__RTFM.DebugTrap
// CHECK-NOT: call void @autortfm_llvm_fail
// CHECK: tail call void @llvm.debugtrap()
extern "C" void DebugTrap()
{
	__builtin_debugtrap();
}

// CHECK: define dso_local void @__RTFM.Trap
// CHECK-NOT: call void @autortfm_llvm_fail
// CHECK: tail call void @llvm.trap()
extern "C" void Trap()
{
	__builtin_trap();
}

// CHECK: define dso_local void @__RTFM.Prefetch
// CHECK-NOT: call void @autortfm_llvm_fail
// CHECK: tail call void @llvm.prefetch
// CHECK: store i32 42
extern "C" void Prefetch(int* Ptr)
{
  __builtin_prefetch(Ptr);
  *Ptr = 42;
}

// CHECK: define dso_local void @__RTFM.PrefetchUEStyle
// CHECK-NOT: call void @autortfm_llvm_fail
// X64: tail call void @llvm.prefetch
// AARCH64: tail call void asm sideeffect "prfm pldl1keep
extern "C" void PrefetchUEStyle(const void* Ptr)
{
	// copied FPlatformMisc::Prefetch
#if defined(CHECK_X64)
	_mm_prefetch(static_cast<const char*>(Ptr), _MM_HINT_T0);
#elif defined(CHECK_AARCH64)
	__asm__ __volatile__("prfm pldl1keep, [%[ptr]]\n" ::[ptr] "r"(Ptr) : );
#else
	#error add support for this platform
#endif
}

#ifdef CHECK_X64
// X64: define dso_local void @__RTFM.Pause
// X64: call void @llvm.x86.sse2.pause
extern "C" void Pause()
{
  _mm_pause();
}

// X64: define dso_local void @__RTFM.SFence
// X64: call void @autortfm_llvm_fail
extern "C" void SFence()
{
  _mm_sfence();
}

// X64: define dso_local void @__RTFM.LFence
// X64: call void @autortfm_llvm_fail
extern "C" void LFence()
{
  _mm_lfence();
}

// X64: define dso_local void @__RTFM.MFence
// X64: call void @autortfm_llvm_fail
extern "C" void MFence()
{
  _mm_mfence();
}
#endif // CHECK_X64
