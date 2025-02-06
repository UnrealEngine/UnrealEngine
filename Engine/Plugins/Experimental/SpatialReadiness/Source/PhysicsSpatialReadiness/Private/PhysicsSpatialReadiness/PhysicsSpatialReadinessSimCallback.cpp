// Copyright Epic Games, Inc. All Rights Reserved.

#include "PhysicsSpatialReadinessSimCallback.h"
#include "PhysicsProxy/SingleParticlePhysicsProxy.h"
#include "Chaos/ChaosEngineInterface.h"
#include "SpatialReadinessHandle.h"

using namespace Chaos;

void FPhysicsSpatialReadinessSimCallback::OnPreSimulate_Internal()
{
}

void FPhysicsSpatialReadinessSimCallback::OnMidPhaseModification_Internal(FMidPhaseModifierAccessor& Accessor)
{
}

void FPhysicsSpatialReadinessSimCallback::OnPostIntegrate_Internal()
{
}

FSpatialReadinessHandle FPhysicsSpatialReadinessSimCallback::AddReadinessVolume(const FBox& Bounds, const FString& Description)
{
	return SpatialReadiness.CreateHandle(Bounds, Description);
}

int32 FPhysicsSpatialReadinessSimCallback::AddUnreadyVolume_Internal(const FBox& Bounds, const FString& Description)
{
	//
	// TODO
	//

	return INDEX_NONE;
}

void FPhysicsSpatialReadinessSimCallback::RemoveUnreadyVolume_Internal(int32 UnreadyVolumeIndex)
{
	//
	// TODO
	//
}
