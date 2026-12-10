// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "GameFeaturesSubsystem.h"
#include "Templates/Function.h"
#include "MTF_GFPTransientTests.h"
#include "MTF_GFPStateObjectTests.generated.h"

/**
 * Drives a transient fixture through a list of target states with GameFeaturePlugin.TransientStateObjects forced to one value, and lets
 * subclasses check its state objects each time the machine settles.
 */
UCLASS(Abstract)
class UMTFGFPSO_StateObjectTestBase : public UMTFGFPTR_LifecycleTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
	virtual void Teardown_Implementation(UModularTestSuite* Suite) override;

protected:
	/** The value GameFeaturePlugin.TransientStateObjects is forced to while the test runs */
	virtual bool UseTransientStateObjects() const
	{
		return true;
	}

	/** The target states the fixture is driven through, in order */
	virtual TConstArrayView<EGameFeatureTargetState> GetSteps() const;

	/** Checks the fixture's state objects once its machine has settled at TargetState, then calls Continue, now or once its own work is done */
	virtual void CheckSettledStateObjects(EGameFeatureTargetState TargetState, TFunction<void()> Continue)
	{
		Continue();
	}

	/** Runs Callback on the next tick: completion callbacks run while the machine is still updating, before it releases state objects */
	void RunOnNextTick(TFunction<void()> Callback);

	FString FixtureName;

private:
	void DriveToStep(int32 StepIndex);
	void RestoreSettings();

	FString FixtureURL;
	bool bForcedSettings = false;
};

/** With transient state objects, a machine that has settled holds no state object at all. */
UCLASS()
class UMTFGFPSO_SettledMachineHoldsNoStateObjects : public UMTFGFPSO_StateObjectTestBase
{
	GENERATED_BODY()

protected:
	virtual void CheckSettledStateObjects(EGameFeatureTargetState TargetState, TFunction<void()> Continue) override;
};

/**
 * With state objects kept for the machine's lifetime, a plugin going up and down has, at every target state it settles at, the same state
 * objects as a fresh plugin driven straight to that target state: no state keeps data from a transition, so creating state objects only
 * for the transition loses nothing.
 */
UCLASS()
class UMTFGFPSO_StateObjectsKeepNoResidueAfterTransition : public UMTFGFPSO_StateObjectTestBase
{
	GENERATED_BODY()

protected:
	virtual bool UseTransientStateObjects() const override
	{
		return false;
	}

	virtual TConstArrayView<EGameFeatureTargetState> GetSteps() const override;
	virtual void CheckSettledStateObjects(EGameFeatureTargetState TargetState, TFunction<void()> Continue) override;

private:
	void CompareWithFreshFixture(const FString& FreshFixtureName, EGameFeatureTargetState TargetState);
};
