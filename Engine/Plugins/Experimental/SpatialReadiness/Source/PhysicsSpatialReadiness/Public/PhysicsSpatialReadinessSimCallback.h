// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Chaos/SimCallbackObject.h"
#include "PhysicsProxy/SingleParticlePhysicsProxy.h"
#include "Chaos/Framework/HashMappedArray.h"
#include "SpatialReadinessAPI.h"

using namespace Chaos;

struct FPhysicsSpatialReadinessSimCallbackInput : public FSimCallbackInput
{
	TSet<FSingleParticlePhysicsProxy*> UnreadyVolumesToAdd;
	TSet<FSingleParticlePhysicsProxy*> UnreadyVolumesToRemove;

	void Reset()
	{
		UnreadyVolumesToAdd.Reset();
		UnreadyVolumesToRemove.Reset();
	}
};

struct FPhysicsSpatialReadinessSimCallback
	: public TSimCallbackObject<
		FPhysicsSpatialReadinessSimCallbackInput,
		FSimCallbackNoOutput,
		ESimCallbackOptions::Presimulate |
		ESimCallbackOptions::MidPhaseModification |
		ESimCallbackOptions::PostIntegrate>
{
	using This = FPhysicsSpatialReadinessSimCallback;

public:
	FPhysicsSpatialReadinessSimCallback()
		: SpatialReadiness(this, &This::AddUnreadyVolume_Internal, &This::RemoveUnreadyVolume_Internal)
		, HashSize(1024)
		, ParticleDataCache_PT(HashSize)
	{ }

	/* begin: TSimCallbackObject */
protected:
	virtual void OnPreSimulate_Internal() override;
	virtual void OnMidPhaseModification_Internal(FMidPhaseModifierAccessor& Accessor) override;
	virtual void OnPostIntegrate_Internal() override;
	/* end: TSimCallbackObject */

public:
	FSpatialReadinessHandle AddReadinessVolume(const FBox& Bounds, const FString& Description);

private:

	FSpatialReadinessAPI SpatialReadiness;
	int32 AddUnreadyVolume_Internal(const FBox& Bounds, const FString& Description);
	void RemoveUnreadyVolume_Internal(int32 UnreadyVolumeIndex);

	// List of unready volume physics proxies. We directly use single particle
	// physics proxy rather than something more generic because we know that
	// we are only going to create static single particles for these volumes. 
	TSparseArray<FSingleParticlePhysicsProxy*> UnreadyVolumeParticles_GT;

	// List of particle handles which represent unready volumes
	TSet<FGeometryParticleHandle*> UnreadyVolumeParticles_PT;

	// Size of the ParticleDataCache
	const uint32 HashSize;

	// This type data is used to create per-particle readiness data.
	struct FParticleDataCacheTraits
	{
		static uint32 GetIDHash(const FGeometryParticleHandle* Particle)
		{
			return MurmurFinalize32(uint32(Particle->UniqueIdx().Idx));
		}
		static bool ElementHasID(const FGeometryParticleHandle* A, const FGeometryParticleHandle* B)
		{
			return A == B;
		}
	};

	using FParticleDataCache = Private::THashMappedArray<FGeometryParticleHandle*, EObjectStateType, FParticleDataCacheTraits>;

	// "Unready" particles are forced to be stationary in PreSimulate, and restored
	// to their previous state in PostIntegrate. The values needed for restoration
	// are stored and mapped back to particle id's in this hash-mapped array.
	FParticleDataCache ParticleDataCache_PT;
};
