// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Self-contained testable assertion macros for Mass.
// These allow Mass runtime checks to log-and-continue during automated tests
// instead of crashing, while behaving as standard ensure/check in production.
//
// @todo: if other engine systems need testable ensures, consider extracting
// this to a standalone TestableAssertions module rather than duplicating.

#include "Containers/Utf8String.h"
#include "Misc/AssertionMacros.h"

#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST

#include "Logging/LogCategory.h"
#include <atomic>

#define UE_API MASSCORE_API

UE_API DECLARE_LOG_CATEGORY_EXTERN(LogMassTestableEnsures, Log, All);

namespace UE::Mass::Test
{
	// Counter indicating how many test scopes are active.
	// When > 0, testable macros log instead of crashing.
	// FBreakpoint::DebugBreak() (in MassDebuggerBreakpoints.cpp) also skips UE_DEBUG_BREAK() so an attached debugger isn't halted by test-driven breakpoint hits.
	// Atomic because testable macros can fire on worker threads while a test scope is being entered or exited.
	UE_API extern std::atomic<int32> TestsInProgress;

	// RAII scope that bumps TestsInProgress for its lifetime.
	// Use in tests that exercise runtime validation paths which would otherwise crash or (for Mass breakpoints) trip UE_DEBUG_BREAK() on an attached debugger.
	struct FInProgressTestScope
	{
		FInProgressTestScope()
		{
			++TestsInProgress;
		}

		~FInProgressTestScope()
		{
			--TestsInProgress;
		}

		FInProgressTestScope(const FInProgressTestScope&) = delete;
		FInProgressTestScope& operator=(const FInProgressTestScope&) = delete;
	};
}

// PVS: callers legitimately pass a literal false condition ("report always"), which expands to
// false && (false) inside the macro and trips V501 (identical operands of &&).
//-V:testableEnsureMsgf(:501
//-V:testableEnsureAlwaysMsgf(:501

// The failure lambda carries the same attributes UE_ENSURE_IMPL2 puts on ensureMsgf's, for the same reason: the
// body expands to a UE_LOGF plus a whole nested ensureMsgf, which the compiler will otherwise inline into every
// caller. UE_COLD asks for it to be kept out of line - __declspec(noinline) on MSVC, which honours it on lambdas
// at /std:c++20 and later, and a hint on clang - while UE_MINSIZE asks clang to optimize it for size.
// UE_DEBUG_SECTION moves it into a separate code section, hopefully out of the instruction cache, and is empty on
// PLATFORM_CPU_ARM_FAMILY. Worth having because callers include per-entity paths such as FMassEntityView's fragment
// accessors.
#define testableEnsureMsgf(InExpression, InFormat, ... ) \
	(LIKELY(!!(InExpression)) || ([&]() UE_COLD UE_MINSIZE UE_DEBUG_SECTION \
		{ \
			if (UNLIKELY(UE::Mass::Test::TestsInProgress > 0)) \
			{ \
				UE_LOGF(LogMassTestableEnsures, Warning, InFormat, ##__VA_ARGS__); \
			} \
			else \
			{ \
				ensureMsgf(false && (InExpression), TEXT("%hs"), *FUtf8String::Printf(InFormat, ##__VA_ARGS__)); \
			} \
		return false; \
		} ()))

#define testableEnsureAlwaysMsgf(InExpression, InFormat, ... ) \
	(LIKELY(!!(InExpression)) || ([&]() UE_COLD UE_MINSIZE UE_DEBUG_SECTION \
		{ \
			if (UNLIKELY(UE::Mass::Test::TestsInProgress > 0)) \
			{ \
				UE_LOGF(LogMassTestableEnsures, Warning, InFormat, ##__VA_ARGS__); \
			} \
			else \
			{ \
				ensureAlwaysMsgf(false && (InExpression), TEXT("%hs"), *FUtf8String::Printf(InFormat, ##__VA_ARGS__)); \
			} \
		return false; \
		} ()))

#define testableCheckf(InExpression, InFormat, ... ) \
	if (UNLIKELY(UE::Mass::Test::TestsInProgress > 0)) \
	{ \
		if (!(InExpression))\
		{ \
			UE_LOGF(LogMassTestableEnsures, Error, InFormat, ##__VA_ARGS__); \
			return; \
		}\
	} \
	else \
	{ \
		checkf(InExpression, TEXT("%hs"), *FUtf8String::Printf(InFormat, ##__VA_ARGS__)); \
	}

#define testableCheckfReturn(InExpression, ReturnExpression, InFormat, ... ) \
	if (UNLIKELY(UE::Mass::Test::TestsInProgress > 0)) \
	{ \
		if (!(InExpression)) \
		{ \
			UE_LOGF(LogMassTestableEnsures, Error, InFormat, ##__VA_ARGS__); \
			ReturnExpression; \
		} \
	} \
	else \
	{ \
		checkf(InExpression, TEXT("%hs"), *FUtf8String::Printf(InFormat, ##__VA_ARGS__)); \
	}

#else // UE_BUILD_SHIPPING || UE_BUILD_TEST

namespace UE::Mass::Test
{
	// No-op counterpart of the scope above. The constructor and destructor are user-provided rather than the
	// struct being left empty so that declaring one still counts as a use: an empty aggregate makes every
	// `FInProgressTestScope Scope;` an unreferenced local (MSVC C4101), which is an error in builds that
	// escalate warnings.
	struct FInProgressTestScope
	{
		FInProgressTestScope() {}
		~FInProgressTestScope() {}

		FInProgressTestScope(const FInProgressTestScope&) = delete;
		FInProgressTestScope& operator=(const FInProgressTestScope&) = delete;
	};
}

#define testableEnsureMsgf(InExpression, InFormat, ... ) ensureMsgf(InExpression, TEXT("%hs"), *FUtf8String::Printf(InFormat, ##__VA_ARGS__))
#define testableEnsureAlwaysMsgf(InExpression, InFormat, ... ) ensureAlwaysMsgf(InExpression, TEXT("%hs"), *FUtf8String::Printf(InFormat, ##__VA_ARGS__))
#define testableCheckf(InExpression, InFormat, ... ) checkf(InExpression, TEXT("%hs"), *FUtf8String::Printf(InFormat, ##__VA_ARGS__))
#define testableCheckfReturn(InExpression, ReturnValue, InFormat, ... ) checkf(InExpression, TEXT("%hs"), *FUtf8String::Printf(InFormat, ##__VA_ARGS__))

#endif

#undef UE_API
