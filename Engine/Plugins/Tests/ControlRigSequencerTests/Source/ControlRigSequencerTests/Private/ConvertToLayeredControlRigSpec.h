// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ModularSpec.h"

#include "ConvertToLayeredControlRigSpec.generated.h"

class UControlRigSequencerTestSuite;

/** Converts a normal Control Rig track to a layered one with Sequencer's Convert To Layered action (QMetry UE-TC-13367). */
UCLASS()
class UConvertToLayeredControlRigSpec : public UModularSpec
{
	GENERATED_BODY()

public:
	virtual TSubclassOf<UModularTestSuite> GetTestSuite_Implementation() const override;
	virtual FString GetTags_Implementation() const override;
	virtual void Setup_Implementation(UModularTestSuite* Suite) override;
	virtual void Teardown_Implementation(UModularTestSuite* Suite) override;
	virtual void Define() override;

private:
	/** The Describes for a rig built at test time, with and without a Backwards Solve event, of the type the enclosing BeforeEach chose. */
	void DefineBuiltRigConversions();

	/** The suite of the current dispatch, which holds the per-test content. */
	UPROPERTY(Transient)
	TWeakObjectPtr<UControlRigSequencerTestSuite> TestSuite;
};
