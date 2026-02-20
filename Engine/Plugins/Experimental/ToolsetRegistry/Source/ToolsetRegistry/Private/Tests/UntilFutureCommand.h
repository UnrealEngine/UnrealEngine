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
	class FUntilFutureCommand : public IAutomationLatentCommand
	{
	public:
		FUntilFutureCommand(
			TFuture<ResultT>&& InWaitOnFuture,
			TFunction<void(ResultT&&)> InFutureCompletion,
			float InTimeout = 5.0f) :
			WaitOnFuture(MoveTemp(InWaitOnFuture)),
			OnFutureCompletion(InFutureCompletion),
			UntilCommand(
				[this]() -> bool
				{
					bool bIsReady = WaitOnFuture.IsReady();
					if (bIsReady)
					{
						OnFutureCompletion(WaitOnFuture.Consume());
					}
					return bIsReady;
				},
				InTimeout)
		{
		}

		virtual bool Update() override
		{
			return UntilCommand.Update();
		}

	private:
		TFuture<ResultT> WaitOnFuture;
		TFunction<void(ResultT&&)> OnFutureCompletion;
		FUntilCommand UntilCommand;
	};
}

#endif  // WITH_DEV_AUTOMATION_TESTS