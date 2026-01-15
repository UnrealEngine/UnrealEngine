// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AutoRTFM.h"
#include "AutoRTFM/Task.h"

#if defined(UE_BUILD_SHIPPING) && UE_BUILD_SHIPPING
#define AUTORTFM_ENABLE_TEST_UTILS 0
#else
#define AUTORTFM_ENABLE_TEST_UTILS 1
#endif

namespace AutoRTFM::Testing
{

// Implemented by the test framework, and called when AUTORTFM_TESTING_ASSERT() fails.
void AssertionFailure(const char* Expression, const char* File, int Line);

#define AUTORTFM_TESTING_ASSERT(Condition)                                                   \
	do                                                                                       \
	{                                                                                        \
		if (!(Condition))                                                                    \
		{                                                                                    \
			AssertionFailure("AUTORTFM_TESTING_ASSERT(" #Condition ")", __FILE__, __LINE__); \
		}                                                                                    \
	} while (false)

// Run the callback in a transaction like Transact, but abort program
// execution if the result is anything other than autortfm_committed.
// Useful for testing.
template <typename TFunctor>
static UE_AUTORTFM_FORCEINLINE void Commit(AUTORTFM_IMPLICIT_ENABLE const TFunctor& Functor)
{
	const ETransactionResult Result = Transact(Functor);
	AUTORTFM_TESTING_ASSERT(ETransactionResult::Committed == Result);
}

// Run the callback in a transaction like Transact, but abort program
// execution if the result is anything other than abort.
template <typename TFunctor>
static UE_AUTORTFM_FORCEINLINE void Abort(AUTORTFM_IMPLICIT_ENABLE const TFunctor& Functor)
{
	const ETransactionResult Result = Transact(Functor);
	AUTORTFM_TESTING_ASSERT(ETransactionResult::Committed != Result);
}

// Force set the AutoRTFM runtime state. Used in testing. Returns the old value.
UE_AUTORTFM_API ForTheRuntime::EAutoRTFMEnabledState ForceSetAutoRTFMRuntime(ForTheRuntime::EAutoRTFMEnabledState State);

struct FEnabledStateResetterScoped final
{
	FEnabledStateResetterScoped(ForTheRuntime::EAutoRTFMEnabledState State) : Original(ForceSetAutoRTFMRuntime(State)) {}
	~FEnabledStateResetterScoped()
	{
		ForceSetAutoRTFMRuntime(Original);
	}

private:
	const ForTheRuntime::EAutoRTFMEnabledState Original;
};

#if AUTORTFM_ENABLE_TEST_UTILS
struct FCrashInfo
{
	// A description of the cause of the crash
	const char* Kind = nullptr;
	// The program counter at the point of the crash. May be null.
	void* ProgramCounter = nullptr;
	// The memory address that caused the crash. May be null.
	void* Address = nullptr;
};

// Sets up a exception / signal handler to call Callback on uncaught exception / fault.
// Can only be called once for the lifetime of the process.
AUTORTFM_DISABLE UE_AUTORTFM_API void OnCrash(TTask<void(const FCrashInfo&)> Callback);

#endif  // AUTORTFM_ENABLE_TEST_UTILS

#undef AUTORTFM_TESTING_ASSERT

}  // namespace AutoRTFM::Testing
