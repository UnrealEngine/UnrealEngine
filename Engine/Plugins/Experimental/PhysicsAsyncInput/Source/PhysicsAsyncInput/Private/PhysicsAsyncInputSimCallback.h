// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Chaos/SimCallbackObject.h"
#include "Templates/SharedPointer.h"

struct FPhysicsAsyncInputThreadState;

/**
 * Sim callback that pumps the physics-thread input consumers and runs Enhanced Input evaluation
 * in the ProcessInputs phase of every live physics sim step (not re-sim).
 */
class FPhysicsAsyncInputSimCallback final
	: public Chaos::TSimCallbackObject<Chaos::FSimCallbackNoInput, Chaos::FSimCallbackNoOutput, Chaos::ESimCallbackOptions::ProcessInputsInternal>
{
public:
	FPhysicsAsyncInputSimCallback()
	{
		ExecutionOrder = -100;
	}

	void SetThreadState(const TSharedPtr<FPhysicsAsyncInputThreadState>& InThreadState)
	{
		ThreadState = InThreadState;
	}

private:
	virtual FName GetFNameForStatId() const override;
	virtual void OnProcessInputs_Internal(int32 PhysicsStep) override;

	/**
	* Provides an entry point into the Async player input queue on the physics thread
	* and lets this SimCallback decide when to drain its queue of events.
	*/
	TSharedPtr<FPhysicsAsyncInputThreadState> ThreadState;
};
