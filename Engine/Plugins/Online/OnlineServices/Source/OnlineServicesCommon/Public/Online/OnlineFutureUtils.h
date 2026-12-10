// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Async/Future.h"
#include "Containers/Array.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"

#include <atomic>

namespace UE::Online {

/**
 * Returns a future that completes once every input future has completed, with their results in the order of the
 * input futures. The awaited futures can complete on different threads at the same time, so each continuation writes
 * only its own pre-sized slot and an atomic countdown picks the last one, which builds the result array and sets the
 * promise once. Results are moved out of each future, so move-only result types work.
 */
template <typename AwaitedType>
TFuture<TArray<AwaitedType>> WhenAll(TArray<TFuture<AwaitedType>>&& Futures)
{
	struct FWhenAllState
	{
		TArray<TOptional<AwaitedType>> Slots;
		std::atomic<int32> NumRemaining{0};
		TPromise<TArray<AwaitedType>> FinalPromise;
	};

	if (Futures.IsEmpty())
	{
		return MakeFulfilledPromise<TArray<AwaitedType>>().GetFuture();
	}
	else
	{
		const int32 NumFutures = Futures.Num();
		TSharedRef<FWhenAllState> WhenAllState = MakeShared<FWhenAllState>();
		WhenAllState->Slots.SetNum(NumFutures);
		WhenAllState->NumRemaining.store(NumFutures, std::memory_order_relaxed);
		TFuture<TArray<AwaitedType>> FinalFuture = WhenAllState->FinalPromise.GetFuture();

		for (int32 Index = 0; Index < NumFutures; ++Index)
		{
			Futures[Index].Then([WhenAllState, Index](TFuture<AwaitedType>&& AwaitedResult)
			{
				WhenAllState->Slots[Index].Emplace(AwaitedResult.Consume());

				if (WhenAllState->NumRemaining.fetch_sub(1, std::memory_order_acq_rel) == 1)
				{
					TArray<AwaitedType> Results;
					Results.Reserve(WhenAllState->Slots.Num());
					for (TOptional<AwaitedType>& Slot : WhenAllState->Slots)
					{
						Results.Emplace(MoveTemp(Slot.GetValue()));
					}
					WhenAllState->FinalPromise.EmplaceValue(MoveTemp(Results));
				}
			});
		}

		return FinalFuture;
	}
}

/* UE::Online */ }
