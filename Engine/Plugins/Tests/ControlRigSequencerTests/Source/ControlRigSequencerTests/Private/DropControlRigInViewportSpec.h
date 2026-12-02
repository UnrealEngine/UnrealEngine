// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ModularSpec.h"

#include "DropControlRigInViewportSpec.generated.h"

class UControlRigSequencerTestSuite;

namespace UE::ControlRigSequencerTests
{
	enum class EControlRigAssetType : uint8;
}

/** Finds a Control Rig in the Content Browser and drops it in the level viewport, which opens it in a new level sequence (QMetry UE-TC-23299). */
UCLASS()
class UDropControlRigInViewportSpec : public UModularSpec
{
	GENERATED_BODY()

public:
	virtual TSubclassOf<UModularTestSuite> GetTestSuite_Implementation() const override;
	virtual FString GetTags_Implementation() const override;
	virtual void Setup_Implementation(UModularTestSuite* Suite) override;
	virtual void Teardown_Implementation(UModularTestSuite* Suite) override;
	virtual void Define() override;

private:
	/**
	 * The test, run with a Control Rig of AssetType: creates the rig, finds it with a Content Browser search, drops it in the
	 * level viewport and, once the drop's deferred setup is done (a later editor tick), checks the level sequence it opens in
	 * Sequencer. Calls Done, the LatentIt's completion that runs the AfterEach, once the checks have run or the wait timed out; a
	 * fatal failure (TEST_REQUIRE_*) before the wait ends the test without it, and the executor still runs the AfterEach.
	 */
	void DropControlRigInViewportBaseTest(UE::ControlRigSequencerTests::EControlRigAssetType AssetType, TFunction<void()> Done);

	/** The suite of the current dispatch, which holds the per-test content. */
	UPROPERTY(Transient)
	TWeakObjectPtr<UControlRigSequencerTestSuite> TestSuite;
};
