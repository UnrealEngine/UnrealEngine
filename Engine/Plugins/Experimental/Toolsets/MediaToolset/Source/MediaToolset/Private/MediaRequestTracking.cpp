// Copyright Epic Games, Inc. All Rights Reserved.

#include "MediaToolsetInternal.h"
#include "Containers/Array.h"
#include "Containers/Ticker.h"
#include "CoreGlobals.h"
#include "Misc/AssertionMacros.h"

namespace UE::MediaToolset::Private
{
	static bool bAcceptingRequests = false;
	static TArray<TSharedRef<FMediaRequest>> ActiveRequests;
	static FTSTicker::FDelegateHandle TickerHandle;

	void InitializeRequests()
	{
		check(IsInGameThread());
		check(ActiveRequests.IsEmpty());
		bAcceptingRequests = true;
	}

	bool IsAcceptingRequests()
	{
		check(IsInGameThread());
		return bAcceptingRequests;
	}

	void AddRequest(const TSharedRef<FMediaRequest>& Request)
	{
		check(IsInGameThread() && bAcceptingRequests);
		ActiveRequests.Add(Request);
		if (!TickerHandle.IsValid())
		{
			TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([](float)
			{
				// A completion listener can mutate ActiveRequests.
				const TArray<TSharedRef<FMediaRequest>> Requests = ActiveRequests;
				for (const TSharedRef<FMediaRequest>& Pending : Requests)
				{
					if (!Pending->Tick())
					{
						ActiveRequests.RemoveSingleSwap(Pending);
					}
				}
				if (ActiveRequests.IsEmpty())
				{
					TickerHandle.Reset();
					return false;
				}
				return true;
			}));
		}
	}

	void ShutdownRequests()
	{
		check(IsInGameThread());
		bAcceptingRequests = false;
		FTSTicker::RemoveTicker(TickerHandle);
		TickerHandle.Reset();
		TArray<TSharedRef<FMediaRequest>> Requests = MoveTemp(ActiveRequests);
		for (const TSharedRef<FMediaRequest>& Request : Requests)
		{
			Request->Cancel();
		}
		for (const TSharedRef<FMediaRequest>& Request : Requests)
		{
			Request->Drain();
		}
	}
#if WITH_DEV_AUTOMATION_TESTS
	bool AreRequestsIdle()
	{
		return ActiveRequests.IsEmpty() && !TickerHandle.IsValid();
	}
#endif
}
