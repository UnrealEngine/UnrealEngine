// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Async/Future.h"
#include "Misc/AutomationTest.h"
#include "Templates/Function.h"
#include "Templates/UnrealTemplate.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::ToolsetRegistry::Internal
{
	// Latent test command that waits until a future is complete or a timeout elapses.
	template<typename ResultT>
	class FUntilFutureCommand
	{
	private:
		struct FState
		{
			TFuture<ResultT> WaitOnFuture;
			TFunction<void(ResultT&&)> OnFutureCompletion;
		};

	public:
		static FUntilCommand* Create(
			TFuture<ResultT>&& InWaitOnFuture,
			TFunction<void(ResultT&&)> InFutureCompletion,
			float InTimeout = 5.0f)
		{
			auto State = MakeShared<FState>();
			State->WaitOnFuture = MoveTemp(InWaitOnFuture);
			State->OnFutureCompletion = InFutureCompletion;
			return new FUntilCommand(
				[State]() -> bool
				{
					bool bIsReady = State->WaitOnFuture.IsReady();
					if (bIsReady)
					{
						State->OnFutureCompletion(State->WaitOnFuture.Consume());
					}
					return bIsReady;
				},
				InTimeout);
		}
	};
}

#endif  // WITH_DEV_AUTOMATION_TESTS