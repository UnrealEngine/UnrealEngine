// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ModularSpec.h"

#include "ConvertToLayeredControlRigSpec.generated.h"

class UControlRigSequencerTestSuite;

namespace UE::ControlRigSequencerTests
{
	enum class EControlRigAssetType : uint8;
}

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
	/** The test, run with a Control Rig of AssetType built at test time with a Backwards Solve event: Convert To Layered converts its track in place. */
	void TestConvertingBuiltRigWithBackwardsSolve(UE::ControlRigSequencerTests::EControlRigAssetType AssetType);

	/** The test, run with a Control Rig of AssetType built at test time without a Backwards Solve event: Convert To Layered is refused and the track stays normal. */
	void TestRefusingToConvertBuiltRigWithoutBackwardsSolve(UE::ControlRigSequencerTests::EControlRigAssetType AssetType);

	/** The suite of the current dispatch, which holds the per-test content. */
	UPROPERTY(Transient)
	TWeakObjectPtr<UControlRigSequencerTestSuite> TestSuite;
};
