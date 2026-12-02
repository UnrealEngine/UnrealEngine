// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ModularSpec.h"
#include "AdditiveTransformSectionSpec.generated.h"

class USequencerTransientWorldTestSuite;

/**
 * Animating an Additive section added to an actor's Transform track (QMetry UE-TC-12444, "Verify that users can
 * animated added Additive Transform section in Sequencer").
 */
UCLASS()
class UAdditiveTransformSectionSpec : public UModularSpec
{
	GENERATED_BODY()

public:
	virtual TSubclassOf<UModularTestSuite> GetTestSuite_Implementation() const override;
	virtual FString GetTags_Implementation() const override;
	virtual void Setup_Implementation(UModularTestSuite* Suite) override;
	virtual void Teardown_Implementation(UModularTestSuite* Suite) override;
	virtual void Define() override;

private:
	/** "+Section > Additive" at frame 0, "Add a new key at the current frame", then the frame-120 values. */
	bool AddAnimatedAdditiveSection(USequencerTransientWorldTestSuite& Suite) const;

	/**
	 * The suite of the test being dispatched. Records a fatal failure (the test stops, the editor keeps running) and returns
	 * null if the spec has no suite.
	 */
	USequencerTransientWorldTestSuite* RequireSuite();

	/**
	 * The suite of the test being dispatched. UModularSpec keeps its bound suite private, so the spec records the one it
	 * is given in Setup; all test content lives on that suite.
	 */
	TWeakObjectPtr<USequencerTransientWorldTestSuite> ActiveSuite;
};
