// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Chaos/SimCallbackObject.h"
#include "Chaos/PBDRigidsEvolutionFwd.h"
#include "Chaos/Particle/ObjectState.h"
#include "PhysicsSolver.h"

using namespace Chaos;

class FChaosScene;
namespace Chaos
{
	class FSingleParticlePhysicsProxy;
}

struct FSpatialReadinessSimCallbackInput : public FSimCallbackInput
{
	TSet<FSingleParticlePhysicsProxy*> UnreadyVolumesToAdd;
	TSet<FSingleParticlePhysicsProxy*> UnreadyVolumesToRemove;

	void Reset()
	{
		UnreadyVolumesToAdd.Reset();
		UnreadyVolumesToRemove.Reset();
	}
};

struct FSpatialReadinessSimCallback
	: public TSimCallbackObject<
		FSpatialReadinessSimCallbackInput,
		FSimCallbackNoOutput,
		ESimCallbackOptions::Presimulate |
		ESimCallbackOptions::ParticleRegister |
		ESimCallbackOptions::MidPhaseModification |
		ESimCallbackOptions::PreIntegrate |
		ESimCallbackOptions::PostIntegrate>
{
	using This = FSpatialReadinessSimCallback;

public:
	FSpatialReadinessSimCallback(FChaosScene& InPhysicsScene);

	// Game thread functions for adding and removing unready volumes
	int32 AddUnreadyVolume_GT(const FBox& Bounds, const FString& Description);
	void RemoveUnreadyVolume_GT(int32 UnreadyVolumeIndex);

	/* begin: TSimCallbackObject */
protected:
	virtual void OnPreSimulate_Internal() override;
	virtual void OnParticlesRegistered_Internal(TArray<FSingleParticlePhysicsProxy*>& RegisteredProxies) override;
	virtual void OnMidPhaseModification_Internal(FMidPhaseModifierAccessor& Accessor) override;
	virtual void OnPreIntegrate_Internal() override;
	virtual void OnPostIntegrate_Internal() override;
	/* end: TSimCallbackObject */

	// Helpers
	FPBDRigidsEvolution* GetEvolution();

	// Functions for freezing and unfreezing all particles in the
	// UnreadyRigidParticles_PT set.
	void FreezeParticles_PT();
	void UnFreezeParticles_PT();

	// Keep a ref to the phys scene so we can add and remove particles
	FChaosScene& PhysicsScene;

	// List of unready volume physics proxies. We directly use single particle
	// physics proxy rather than something more generic because we know that
	// we are only going to create static single particles for these volumes. 
	TSparseArray<FSingleParticlePhysicsProxy*> UnreadyVolumeParticles_GT;

	// List of particle handles which represent unready volumes
	TSet<FSingleParticlePhysicsProxy*> UnreadyVolumeParticles_PT;

	// List of particle handles which represent particles that interacted with unready volumes
	TSet<FPBDRigidParticleHandle*> UnreadyRigidParticles_PT;

	// "Unready" particles are forced to be stationary in PreSimulate, and restored
	// to their previous state in PostIntegrate. The values needed for restoration
	// are stored and mapped back to particle id's in this hash-mapped array.
	TArray<TPair<FGeometryParticleHandle*, EObjectStateType>> ParticleDataCache_PT;
};
