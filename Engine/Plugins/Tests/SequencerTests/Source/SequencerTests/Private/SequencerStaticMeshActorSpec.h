// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ModularSpec.h"
#include "SequencerStaticMeshActorSpec.generated.h"

class USequencerEditorTestSuite;

/**
 * QMetry UE-TC-12654 "Sequencer - Static Mesh - Basics": binding a Static Mesh Actor in a Level Sequence and animating its
 * transform, visibility and Static Mesh component, then deleting the sequence. Runs in the editor world of
 * USequencerEditorTestSuite, which holds the content the test works on.
 */
UCLASS()
class USequencerStaticMeshActorSpec : public UModularSpec
{
	GENERATED_BODY()

public:
	virtual TSubclassOf<UModularTestSuite> GetTestSuite_Implementation() const override;
	virtual FString GetTags_Implementation() const override;
	virtual float GetPhaseTimeout_Implementation() const override;
	virtual void Setup_Implementation(UModularTestSuite* Suite) override;
	virtual void Teardown_Implementation(UModularTestSuite* Suite) override;
	virtual void Define() override;

private:
	/**
	 * The suite of the test being dispatched, with its Level Sequence and SM_Cube. Records a fatal failure (the test stops, the
	 * editor keeps running) and returns null if the spec has no suite or the suite's content was not built.
	 */
	USequencerEditorTestSuite* RequireSuite();

	/**
	 * The suite of the test being dispatched. UModularSpec keeps its bound suite private, so the spec records the one it
	 * is given in Setup; all test content lives on that suite.
	 */
	TWeakObjectPtr<USequencerEditorTestSuite> ActiveSuite;
};
