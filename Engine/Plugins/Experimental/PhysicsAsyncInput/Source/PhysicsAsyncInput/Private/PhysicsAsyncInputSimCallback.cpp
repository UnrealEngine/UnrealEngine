// Copyright Epic Games, Inc. All Rights Reserved.

#include "PhysicsAsyncInputSimCallback.h"

#include "PBDRigidsSolver.h"
#include "PhysicsAsyncInputThreadState.h"
#include "UObject/NameTypes.h"

FName FPhysicsAsyncInputSimCallback::GetFNameForStatId() const
{
	constexpr static FLazyName StaticName("FPhysicsAsyncInputSimCallback");
	return StaticName;
}

void FPhysicsAsyncInputSimCallback::OnProcessInputs_Internal(int32 PhysicsStep)
{
	// Re-sims have their own replay input already, we don't want to evaluate twice for them
	const Chaos::FPhysicsSolverBase* MySolver = GetSolver();
	if (!MySolver || MySolver->IsResimming())
	{
		return;
	}

	if (ThreadState.IsValid())
	{
		// This will drain the queue of input events from the input thread here on 
		// the physics thread, and then fire any enhanced input events that occured.
		ThreadState->EvaluateOnPhysicsThread(static_cast<float>(GetSolver()->GetLastDt()));
	}
}
