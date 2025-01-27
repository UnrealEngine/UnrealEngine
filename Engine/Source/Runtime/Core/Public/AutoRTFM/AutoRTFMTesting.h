// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AutoRTFM.h"

#if defined(UE_AUTORTFM_STANDALONE)
#include <assert.h>
#define UE_AUTORTFM_CHECK(x) assert(x)
#else
#include <Misc/AssertionMacros.h>
#define UE_AUTORTFM_CHECK(x) check(x)
#endif

namespace AutoRTFM
{
namespace Testing
{
	// Run the callback in a transaction like Transact, but abort program
	// execution if the result is anything other than autortfm_committed.
	// Useful for testing.
	template<typename TFunctor>
	static UE_AUTORTFM_FORCEINLINE void Commit(const TFunctor& Functor)
	{
		const ETransactionResult Result = Transact(Functor);
		UE_AUTORTFM_CHECK(ETransactionResult::Committed == Result);
	}

	// Run the callback in a transaction like Transact, but abort program
	// execution if the result is anything other than abort.
	template<typename TFunctor>
	static UE_AUTORTFM_FORCEINLINE void Abort(const TFunctor& Functor)
	{
		const ETransactionResult Result = Transact(Functor);
		UE_AUTORTFM_CHECK(ETransactionResult::Committed != Result);
	}

	// Force set the AutoRTFM runtime state. Used in testing. Returns the old value.
	UE_AUTORTFM_API ForTheRuntime::EAutoRTFMEnabledState ForceSetAutoRTFMRuntime(ForTheRuntime::EAutoRTFMEnabledState State);

	struct FEnabledStateResetterScoped final
	{
		FEnabledStateResetterScoped(ForTheRuntime::EAutoRTFMEnabledState State) : Original(ForceSetAutoRTFMRuntime(State)) {}
		~FEnabledStateResetterScoped() { ForceSetAutoRTFMRuntime(Original); }

	private:
		const ForTheRuntime::EAutoRTFMEnabledState Original;
	};
} // namespace Testing

} // namespace AutoRTFM
