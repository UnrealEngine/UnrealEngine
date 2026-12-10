// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RigLogic5TestsModule.h"

#include "RL5Residency.h"

#include "Misc/AutomationTest.h"
#include "Modules/ModuleManager.h"

void FRigLogic5TestsModule::StartupModule()
{
#if WITH_DEV_AUTOMATION_TESTS
	OnTestEnd = FAutomationTestFramework::Get().OnTestEndEvent.AddRaw(this, &FRigLogic5TestsModule::AnswerTheHeldReads);
#endif
}

void FRigLogic5TestsModule::ShutdownModule()
{
#if WITH_DEV_AUTOMATION_TESTS
	FAutomationTestFramework::Get().OnTestEndEvent.Remove(OnTestEnd);
#endif
}

void FRigLogic5TestsModule::AddHeldSource(TFunction<bool()>&& AtTestEnd)
{
	check(IsInGameThread());
	HeldSources.Add(MoveTemp(AtTestEnd));
}

void FRigLogic5TestsModule::AnswerTheHeldReads(FAutomationTestBase* Test)
{
	check(IsInGameThread());
	// A source ends with its image, on the game thread or on the release's worker: once the releases have ended none
	// ends behind this thread's back, and one holding a read cannot end, its read holding the image.
	FRL5Residency::WaitForReleases();
	TArray<TFunction<bool()>> Walked = MoveTemp(HeldSources);
	HeldSources.Reset();
	for (TFunction<bool()>& Each : Walked)
	{
		if (Each())
		{
			HeldSources.Add(MoveTemp(Each));
		}
	}
}

IMPLEMENT_MODULE(FRigLogic5TestsModule, RigLogic5Tests)
