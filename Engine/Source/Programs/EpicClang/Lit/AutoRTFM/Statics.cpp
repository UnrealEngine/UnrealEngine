// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ %linux_x64_options -fautortfm -fno-exceptions -S -emit-llvm -O3 -o %t_linx64opt.ll %s
// RUN: FileCheck %s %filecheck_options --input-file=%t_linx64opt.ll --check-prefixes "CHECK,CXACHECK"

// RUN: clang++ %linux_aarch64_options -fautortfm -fno-exceptions -S -emit-llvm -O3 -o %t_linaarch64opt.ll %s
// RUN: FileCheck %s %filecheck_options --input-file=%t_linaarch64opt.ll --check-prefixes "CHECK,CXACHECK"

// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /O2 /Fo%t_winopt.ll %s
// RUN: FileCheck %s %filecheck_options --input-file=%t_winopt.ll --check-prefixes "CHECK,WINCHECK"

// Tests AutoRTFM's handling of C++ static-local initializers.
//
// The Clang frontend (CGDeclCXX.cpp::EmitCXXGlobalVarDeclInit calls into
// the AutoRTFM helpers in clang/AutoRTFM/CodeGen.cpp) emits the init
// body inline, bracketed by:
//   * autortfm_begin_mode(open) (handle stored in alloca for EH unwind)
//   * autortfm_pre_static_local_initializer()
//   * <init body, including any __cxa_atexit destructor registration>
//   * autortfm_post_static_local_initializer()
//   * autortfm_end_mode(handle, open)
// and the outer __cxa_guard_acquire / __cxa_guard_release (Itanium) or
// _Init_thread_header / _Init_thread_footer (Microsoft) pair sits in the
// surrounding function, emitted by Clang's standard guarded-init
// machinery.
//
// The pre/post-hook calls are nested INSIDE the begin/end_mode bracket so
// they run while the context is in open mode. The runtime hooks
// (autortfm_pre_static_local_initializer / autortfm_post_static_local_initializer)
// are AUTORTFM_DISABLE and have no closed clone; calling them from the
// surrounding enable/closed context would resolve to a non-existent
// closed lookup.
//
// In the open variant of an enable-mode function the markers survive as
// no-ops (ConvertModeMarkers strips them). In the closed clone they
// convert to autortfm_maybe_throw at the open->enabled boundary at the
// END of the bracket (after the post-hook).

#include "AutoRTFM.h"
#include <cstdarg>

struct Cacheroo final
{
	[[clang::noinline]] int* GetNext()
	{
		return &Payload[Offset++];
	}

private:
	int Payload[1024];
	int Offset = 0;
};

extern "C" void Pre();
extern "C" void Post();

// Open variant: guard acquire, pre/post inline around init body, guard release.
// CHECK-LABEL: @LocalStatic()
// CHECK:                  call void @Pre()
// CHECK-NOT:              call void @autortfm_llvm_fail
// WINCHECK:               call void @_Init_thread_header(
// CXACHECK:               call i32 @__cxa_guard_acquire(
// CHECK:                  call void @autortfm_pre_static_local_initializer()
// CHECK:                  call void @autortfm_post_static_local_initializer()
// WINCHECK:               call void @_Init_thread_footer(
// CXACHECK:               call void @__cxa_guard_release(
// CHECK:                  call void @Post()
// CHECK-NOT:              autortfm_static_init

// Closed clone: pre/post called via __RTFM.$lookup. The marker boundary
// converts to autortfm_maybe_throw().
// CHECK-LABEL: @__RTFM.LocalStatic()
// WINCHECK:               call void @_Init_thread_header(
// CXACHECK:               call i32 @__cxa_guard_acquire(
// CHECK:                  call void @autortfm_pre_static_local_initializer()
// CHECK:                  call void @autortfm_post_static_local_initializer()
// CHECK:                  call void @autortfm_maybe_throw()
// WINCHECK:               call void @_Init_thread_footer(
// CXACHECK:               call void @__cxa_guard_release(
// CHECK-NOT:              autortfm_static_init

extern "C" int* LocalStatic()
{
	Pre();
	static Cacheroo Cache;
	Post();
	int* const Result = Cache.GetNext();
	*Result = 42;
	return Result;
}

int SomeGlobalCount = 42;
int SomeOtherGlobalCount = 0;

struct SomeStruct final
{
	SomeStruct()
	{
		float Data = 42.0f;

		for (int I = 0; I < SomeGlobalCount; I++)
		{
			Data *= I;
			Payload[I] = Data;
		}
	}

	float Payload[128];
};

// CHECK-LABEL: @__RTFM.LocalStaticWithBranch
// CHECK-NOT:   call void @autortfm_llvm_fail
// WINCHECK:    call void @_Init_thread_header
// CXACHECK:    call i32 @__cxa_guard_acquire
// CHECK:       call void @autortfm_pre_static_local_initializer()
// CHECK:       call void @autortfm_post_static_local_initializer()
// CHECK:       call void @autortfm_maybe_throw()
// WINCHECK:    call void @_Init_thread_footer
// CXACHECK:    call void @__cxa_guard_release
extern "C" float LocalStaticWithBranch()
{
	static SomeStruct Cache;
	return Cache.Payload[SomeOtherGlobalCount];
}

// Two consecutive static-locals: each gets its own bracketed init.
// CHECK-LABEL: @__RTFM.TwoStatics
// CHECK-NOT:   call void @autortfm_llvm_fail
// WINCHECK:    call void @_Init_thread_header
// CXACHECK:    call i32 @__cxa_guard_acquire
// CHECK:       call void @autortfm_pre_static_local_initializer()
// CHECK:       call void @autortfm_post_static_local_initializer()
// CHECK:       call void @autortfm_maybe_throw()
// WINCHECK:    call void @_Init_thread_footer
// CXACHECK:    call void @__cxa_guard_release
// WINCHECK:    call void @_Init_thread_header
// CXACHECK:    call i32 @__cxa_guard_acquire
// CHECK:       call void @autortfm_pre_static_local_initializer()
// CHECK:       call void @autortfm_post_static_local_initializer()
// CHECK:       call void @autortfm_maybe_throw()
// WINCHECK:    call void @_Init_thread_footer
// CXACHECK:    call void @__cxa_guard_release
extern "C" int* TwoStatics(int** Out)
{
	static Cacheroo Cache1;
	static Cacheroo Cache2;
	int* const Result1 = Cache1.GetNext();
	*Result1 = 42;
	int* const Result2 = Cache2.GetNext();
	*Result2 = 42;
	*Out = Result2;
	return Result1;
}

extern "C" [[clang::always_inline]] int* InlineMeAlways()
{
	static Cacheroo Cache;
	return Cache.GetNext();
}

// Two inlined copies of the same static-local: each call site brings its
// own guard + bracket + init body.
// CHECK-LABEL: @__RTFM.SameStaticTwice
// WINCHECK:    call void @_Init_thread_header
// CXACHECK:    call i32 @__cxa_guard_acquire
// CHECK:       call void @autortfm_pre_static_local_initializer()
// CHECK:       call void @autortfm_post_static_local_initializer()
// CHECK:       call void @autortfm_maybe_throw()
// WINCHECK:    call void @_Init_thread_footer
// CXACHECK:    call void @__cxa_guard_release
// WINCHECK:    call void @_Init_thread_header
// CXACHECK:    call i32 @__cxa_guard_acquire
// CHECK:       call void @autortfm_pre_static_local_initializer()
// CHECK:       call void @autortfm_post_static_local_initializer()
// CHECK:       call void @autortfm_maybe_throw()
// WINCHECK:    call void @_Init_thread_footer
// CXACHECK:    call void @__cxa_guard_release
extern "C" int* SameStaticTwice(int I)
{
	if (0 == I)
	{
		int* Next = InlineMeAlways();
		*Next = 42;
		return Next;
	}
	else if (0 < I)
	{
		return InlineMeAlways();
	}
	else
	{
		return nullptr;
	}
}

// IsClosed() inside a static-local init folds to false (init runs open).
// CHECK-LABEL: @__RTFM.IsClosedInStaticLocal()
// WINCHECK:    call void @_Init_thread_header
// CXACHECK:    call i32 @__cxa_guard_acquire
// CHECK:       call void @autortfm_pre_static_local_initializer()
// CHECK-NOT:   call {{.*}} ptr @"__RTFM.$lookup.autortfm_is_closed"
// CHECK:       call void @autortfm_post_static_local_initializer()
// CHECK:       call void @autortfm_maybe_throw()
// WINCHECK:    call void @_Init_thread_footer
// CXACHECK:    call void @__cxa_guard_release
extern "C" bool IsClosedInStaticLocal()
{
	struct MyStruct final
	{
		bool bWasClosedAtConstruction = autortfm_is_closed();
	};

	static MyStruct Mine;
	return Mine.bWasClosedAtConstruction;
}

// IsTransactional() inside a static-local init folds to false (init runs open).
// CHECK-LABEL: @__RTFM.IsTransactionalInStaticLocal()
// WINCHECK:    call void @_Init_thread_header
// CXACHECK:    call i32 @__cxa_guard_acquire
// CHECK:       call void @autortfm_pre_static_local_initializer()
// CHECK:       call void @autortfm_post_static_local_initializer()
// CHECK:       call void @autortfm_maybe_throw()
// WINCHECK:    call void @_Init_thread_footer
// CXACHECK:    call void @__cxa_guard_release
extern "C" bool IsTransactionalInStaticLocal()
{
	struct MyStruct final
	{
		bool bWasTransactionalAtConstruction = AutoRTFM::IsTransactional();
	};

	static MyStruct Mine;
	return Mine.bWasTransactionalAtConstruction;
}

extern "C" bool ExternFn();

int vprintf(const char *, va_list);

// Static-local in a variadic function should still compile and emit the
// bracketed init.
// CHECK-LABEL: @__RTFM.UsesVariadics(ptr noundef %{{0|Msg}}, ...)
// WINCHECK:    call void @_Init_thread_header
// CXACHECK:    call i32 @__cxa_guard_acquire
// CHECK:       call void @autortfm_pre_static_local_initializer()
// CHECK:       call void @autortfm_post_static_local_initializer()
// WINCHECK:    call void @_Init_thread_footer
// CXACHECK:    call void @__cxa_guard_release
extern "C" bool UsesVariadics(const char* Msg, ...)
{
	static bool StaticLocal = ExternFn();
	std::va_list Args;
	va_start(Args, Msg);
	vprintf(Msg, Args);
	va_end(Args);
	return StaticLocal;
}

// Unreachable static-init: dead code, no guard / bracket emitted.
// CHECK-LABEL: @UnreachableStaticInit()
// CHECK:       ret i1 false
// CHECK-LABEL: @__RTFM.UnreachableStaticInit()
// CHECK:       ret i1 false
extern "C" bool UnreachableStaticInit()
{
	return false;
	static bool StaticLocal = ExternFn();
	return StaticLocal;
}

// Internal-mode function: no closed clone, no autortfm bracketing
// (internal callers don't get the wrap - matrix skip).
// CHECK-LABEL: i1 @AutoRTFMInternal()
// WINCHECK:    call void @_Init_thread_header
// CXACHECK:    call i32 @__cxa_guard_acquire
// CHECK-NOT:   autortfm_pre_static_local_initializer
// CHECK-NOT:   autortfm_post_static_local_initializer
// CHECK:       {{call|call zeroext}} i1 @ExternFn()
// WINCHECK:    call void @_Init_thread_footer
// CXACHECK:    call void @__cxa_guard_release
extern "C"
[[clang::autortfm(autortfm_mode_internal)]] bool AutoRTFMInternal()
{
	static bool StaticLocal = ExternFn();
	return StaticLocal;
}
