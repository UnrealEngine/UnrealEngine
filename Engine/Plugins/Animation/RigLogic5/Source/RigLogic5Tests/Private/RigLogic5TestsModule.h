// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Delegates/IDelegateInstance.h"
#include "Modules/ModuleInterface.h"
#include "Templates/Function.h"

class FAutomationTestBase;

// At every test's end each held byte source alive answers the reads it holds Failed: a read a test left unanswered on
// any path it returned on would hold its task in flight for good, and the next save's FinishAllCompilation waits for
// that task on the game thread.
class FRigLogic5TestsModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	// On the game thread, by a held byte source at its making. AtTestEnd answers what its source holds and returns
	// whether the source stands; one that has ended is dropped.
	void AddHeldSource(TFunction<bool()>&& AtTestEnd);
	// Bound to the automation framework's test end; called by a test alone to pin it.
	void AnswerTheHeldReads(FAutomationTestBase* Test);

private:

	TArray<TFunction<bool()>> HeldSources;
	FDelegateHandle OnTestEnd;
};
