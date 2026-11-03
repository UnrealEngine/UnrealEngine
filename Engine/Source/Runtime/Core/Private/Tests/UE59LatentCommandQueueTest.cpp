// Copyright Epic Games, Inc. All Rights Reserved.

// UE59 (review R5 P1, lead's decision: UE5/Main 53866810, 54523058, 54665462 as in UE6): what a latent command
// enqueues from its Update() runs right after it, in FIFO order, ahead of the commands that were already waiting.
// Review r5 P6-1: that order is behind Automation.LatentQueue.UpstreamOrder; the default keeps 5.8's.

#include "Misc/AutomationTest.h"
#include "HAL/IConsoleManager.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE59LatentCommandQueueTest
{
	// Sets Automation.LatentQueue.UpstreamOrder for this test and returns the value to restore.
	static bool SetUpstreamOrder(bool bValue)
	{
		IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("Automation.LatentQueue.UpstreamOrder"));
		const bool bOld = CVar ? CVar->GetBool() : false;
		if (CVar)
		{
			CVar->Set(bValue, ECVF_SetByCode);
		}
		return bOld;
	}

	// A enqueues 2 and 3 while it runs; B (4) and the checking command were queued before A ran.
	static void QueueCommands(FAutomationTestBase* Test, bool bUpstreamOrder, const TArray<int32>& Expected, const TCHAR* What)
	{
		const bool bOld = SetUpstreamOrder(bUpstreamOrder);
		const TSharedRef<TArray<int32>> Order = MakeShared<TArray<int32>>();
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
		ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Test, Order, Expected, What, bOld]()
		{
			Test->TestTrue(What, *Order == Expected);
			Order->Add(5);
			SetUpstreamOrder(bOld);
			return true;
		}));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUE59LatentCommandQueueOrderTest, "System.Core.Misc.UE59LatentCommandQueue.EnqueuedRunNext",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FUE59LatentCommandQueueOrderTest::RunTest(const FString& Parameters)
{
	UE59LatentCommandQueueTest::QueueCommands(this, true, { 1, 2, 3, 4 },
		TEXT("UpstreamOrder=1: A's commands run right after it, in order, before B and C"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUE59LatentCommandQueueFifoTest, "System.Core.Misc.UE59LatentCommandQueue.Fifo58",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FUE59LatentCommandQueueFifoTest::RunTest(const FString& Parameters)
{
	UE59LatentCommandQueueTest::QueueCommands(this, false, { 1, 4 },
		TEXT("UpstreamOrder=0 (5.8): A's commands are appended, after B and C"));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
