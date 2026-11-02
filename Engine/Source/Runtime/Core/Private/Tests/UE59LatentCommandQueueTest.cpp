// Copyright Epic Games, Inc. All Rights Reserved.

// UE59 (review R5 P1, lead's decision: UE5/Main 53866810, 54523058, 54665462 as in UE6): what a latent command
// enqueues from its Update() runs right after it, in FIFO order, ahead of the commands that were already waiting.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUE59LatentCommandQueueOrderTest, "System.Core.Misc.UE59LatentCommandQueue.EnqueuedRunNext",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FUE59LatentCommandQueueOrderTest::RunTest(const FString& Parameters)
{
	const TSharedRef<TArray<int32>> Order = MakeShared<TArray<int32>>();

	// A enqueues D and E while it runs: they run next, D before E, ahead of B and C, which were queued first.
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Order]()
	{
		Order->Add(1);
		ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Order]()
		{
			Order->Add(2);
			return true;
		}));
		ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Order]()
		{
			Order->Add(3);
			return true;
		}));
		return true;
	}));
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Order]()
	{
		Order->Add(4);
		return true;
	}));
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Order]()
	{
		TestTrue(TEXT("A's commands run right after it, in order, before B and C"), *Order == TArray<int32>({ 1, 2, 3, 4 }));
		Order->Add(5);
		return true;
	}));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
