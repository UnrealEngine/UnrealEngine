// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "AutoRTFM.h"
#include "Chaos/Framework/Parallel.h"
#include "Templates/UnrealTemplate.h"

#if WITH_DEV_AUTOMATION_TESTS

#define CHECK_EQ(A, B) \
	do { TestEqual(TEXT(__FILE__ ":" UE_STRINGIZE(__LINE__) ": TestEqual(" #A ", " #B ")"), (A), (B)); } while (0)

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAutoRTFMChaosParallel, "AutoRTFM + ChaosParallel", \
	                             EAutomationTestFlags::EngineFilter | EAutomationTestFlags::ClientContext | \
								 EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext)

bool FAutoRTFMChaosParallel::RunTest(const FString& Parameters)
{
	if (!AutoRTFM::ForTheRuntime::IsAutoRTFMRuntimeEnabled())
	{
		ExecutionInfo.AddEvent(FAutomationEvent(EAutomationEventType::Info,
								                TEXT("SKIPPED 'FAutoRTFMChaosParallel' test. AutoRTFM disabled.")));
		return true;
	}

	TGuardValue<bool> SingleWorkerGuard(Chaos::bSingleWorkerPhysics, false);
	const int32 InstanceCountAtThreshold = Chaos::GlobalSmallBatchSize;

	CHECK_EQ(Chaos::ShouldExecuteTasks(InstanceCountAtThreshold), true);

	bool bShouldExecuteInClosed = true;
	bool bShouldExecuteInOpen = false;
	AutoRTFM::Transact([&]
		{
			bShouldExecuteInClosed = Chaos::ShouldExecuteTasks(InstanceCountAtThreshold);
			AutoRTFM::Open([&]
				{
					bShouldExecuteInOpen = Chaos::ShouldExecuteTasks(InstanceCountAtThreshold);
				});
		});

	CHECK_EQ(bShouldExecuteInClosed, false);
	CHECK_EQ(bShouldExecuteInOpen, true);

	return true;
}

#undef CHECK_EQ

#endif // WITH_DEV_AUTOMATION_TESTS
