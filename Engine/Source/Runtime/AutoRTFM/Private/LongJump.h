// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if UE_AUTORTFM

#include "BuildMacros.h"
#include "Utils.h"

#include <setjmp.h>

#if AUTORTFM_PLATFORM_WINDOWS && AUTORTFM_ARCHITECTURE_X64  // We only have an Windows X64 implementation right now.
#define AUTORTFM_USE_SAVE_RESTORE_CONTEXT 1
#else
#define AUTORTFM_USE_SAVE_RESTORE_CONTEXT 0
#endif

// The builtins save the frame pointer, stack pointer, and resume address;
// the compiler handles live values across the jump.
#if !AUTORTFM_USE_SAVE_RESTORE_CONTEXT && defined(__clang__)
#if !AUTORTFM_PLATFORM_WINDOWS && defined(__x86_64__) && !defined(__SHSTK__) \
	&& !AUTORTFM_TSAN_ENABLED && !AUTORTFM_ASAN_ENABLED && !__has_feature(memory_sanitizer)
#define AUTORTFM_USE_BUILTIN_SETJMP 1
#endif
#endif
#ifndef AUTORTFM_USE_BUILTIN_SETJMP
#define AUTORTFM_USE_BUILTIN_SETJMP 0
#endif

namespace AutoRTFM
{

// setjmp/longjmp that doesn't do any unwinding (no C++ destructor calls, no messing with OS
// signal states - just saving/restoring CPU state). Although it's the setjmp/longjmp everyone
// knows and loves, it's exposed as a try/catch/throw API to make it less error-prone.
class AUTORTFM_DISABLE FLongJump
{
public:
	FLongJump()
	{
		memset(this, 0, sizeof(*this));
	}

	template <typename TTryFunctor, typename TCatchFunctor>
	void TryCatch(const TTryFunctor& TryFunctor, const TCatchFunctor& CatchFunctor);

	[[noreturn]] void Throw();

private:
#if AUTORTFM_USE_SAVE_RESTORE_CONTEXT
	AUTORTFM_DISABLE static bool SaveContext(void* Buffer);
	AUTORTFM_DISABLE [[noreturn]] static void RestoreContext(void* Context);
	static constexpr size_t ContextSize = 256;
	static constexpr size_t ContextAlignment = 16;
	alignas(ContextAlignment) std::byte Context[ContextSize];
#elif AUTORTFM_USE_BUILTIN_SETJMP
	// __builtin_setjmp needs five pointer-sized words.
	void* JmpBuf[5];
#else
	jmp_buf JmpBuf;
#endif
	bool bIsSet;
};

template <typename TTryFunctor, typename TCatchFunctor>
void FLongJump::TryCatch(const TTryFunctor& TryFunctor, const TCatchFunctor& CatchFunctor)
{
	AUTORTFM_ASSERT(!bIsSet);

#if AUTORTFM_NOTIFY_ON_THROW
	void* const UserData = GExternAPI.OnEnterTry ? GExternAPI.OnEnterTry() : nullptr;
#endif

#if AUTORTFM_USE_SAVE_RESTORE_CONTEXT
	if (!SaveContext(Context))
#elif AUTORTFM_USE_BUILTIN_SETJMP
	if (!__builtin_setjmp(JmpBuf))
#elif AUTORTFM_PLATFORM_WINDOWS
	if (!setjmp(JmpBuf))
#elif AUTORTFM_TSAN_ENABLED
	// Match longjmp in Throw().
	if (!setjmp(JmpBuf))
#else
	if (!_setjmp(JmpBuf))
#endif
	{
		bIsSet = true;
		TryFunctor();
		bIsSet = false;
	}
	else
	{
		AUTORTFM_ASSERT(bIsSet);
		bIsSet = false;

#if AUTORTFM_NOTIFY_ON_THROW
		if (GExternAPI.OnThrow)
		{
			GExternAPI.OnThrow(UserData);
		}
#endif

		CatchFunctor();
	}
}

#if AUTORTFM_USE_BUILTIN_SETJMP
// __builtin_longjmp must not be called from the same function that calls __builtin_setjmp, so Throw()
// must never be inlined into a function that also inlines TryCatch().
UE_AUTORTFM_FORCENOINLINE
#endif
inline void FLongJump::Throw()
{
	AUTORTFM_ASSERT(bIsSet);
#if AUTORTFM_USE_SAVE_RESTORE_CONTEXT
	RestoreContext(Context);
#elif AUTORTFM_USE_BUILTIN_SETJMP
	__builtin_longjmp(JmpBuf, 1);
#elif AUTORTFM_PLATFORM_WINDOWS
	longjmp(JmpBuf, 1);
#elif AUTORTFM_TSAN_ENABLED
	// TSan needs longjmp to unwind its shadow stack on abort; it does not intercept _longjmp.
	// With glibc, setjmp/longjmp leaves the signal mask unchanged.
	longjmp(JmpBuf, 1);
#else
	_longjmp(JmpBuf, 1);
#endif
}

}  // namespace AutoRTFM

#endif  // UE_AUTORTFM
