// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ModularSpec.h"

#include "BaseControlRigSequencerSpec.generated.h"

class UControlRigSequencerTestSuite;

/**
 * Base of the Control Rig in Sequencer specs: binds each spec to UControlRigSequencerTestSuite and keeps the suite of the
 * current dispatch in TestSuite. Abstract only so test discovery does not list it as a spec of its own.
 */
UCLASS(Abstract)
class UBaseControlRigSequencerSpec : public UModularSpec
{
	GENERATED_BODY()

public:
	virtual TSubclassOf<UModularTestSuite> GetTestSuite_Implementation() const override;
	virtual void Setup_Implementation(UModularTestSuite* Suite) override;
	virtual void Teardown_Implementation(UModularTestSuite* Suite) override;

protected:
	/**
	 * The suite of the current dispatch, which holds the per-test content. One spec object is shared across dispatches and
	 * UModularSpec keeps its bound suite private, so Setup records it and Teardown clears it.
	 */
	UPROPERTY(Transient)
	TWeakObjectPtr<UControlRigSequencerTestSuite> TestSuite;
};
