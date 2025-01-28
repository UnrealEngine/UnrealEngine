// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Chaos/SimCallbackObject.h"
#include "PhysicsProxy/SingleParticlePhysicsProxy.h"
#include "Chaos/Framework/HashMappedArray.h"

using namespace Chaos;
/*
using Chaos::FSimCallbackInput;
using Chaos::FSimCallbackOutput;
using Chaos::FSimCallbackNoInput;
using Chaos::FSimCallbackNoOutput;
using Chaos::TSimCallbackObject;
using Chaos::FSingleParticlePhysicsProxy;
using Chaos::FGeometryParticleHandle;
using Chaos::FMidPhaseModifierAccessor;
*/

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

struct FPhysicsSpatialReadinessSimCallback : public TSimCallbackObject<
	FPhysicsSpatialReadinessSimCallbackInput,
	FSimCallbackNoOutput,
	ESimCallbackOptions::Presimulate |
	ESimCallbackOptions::MidPhaseModification |
	ESimCallbackOptions::PostIntegrate>
{
public:
	FPhysicsSpatialReadinessSimCallback()
		: HashSize(1024)
		, ParticleDataCache(HashSize)
	{ }

protected:

	/* begin: TSimCallbackObject */
	virtual void OnPreSimulate_Internal() override;
	virtual void OnMidPhaseModification_Internal(FMidPhaseModifierAccessor& Accessor) override;
	virtual void OnPostIntegrate_Internal() override;
	/* end: TSimCallbackObject */

private:

	// List of particle handles which represent unready volumes
	TSet<FGeometryParticleHandle*> UnreadyVolumes;

	// Size of the ParticleDataCache
	uint32 HashSize;

	// This type data is used to create per-particle readiness data.
	struct FParticleDataCacheTraits
	{
		static uint32 GetIDHash(const FGeometryParticleHandle* Particle) { return MurmurFinalize32(uint32(Particle->UniqueIdx().Idx)); }
		static bool ElementHasID(const FGeometryParticleHandle* A, const FGeometryParticleHandle* B) { return A == B; }
	};
	using FParticleDataCache = Private::THashMappedArray<FGeometryParticleHandle*, EObjectStateType, FParticleDataCacheTraits>;

	// "Unready" particles are forced to be stationary in PreSimulate, and restored
	// to their previous state in PostIntegrate. The values needed for restoration
	// are stored and mapped back to particle id's in this hash-mapped array.
	FParticleDataCache ParticleDataCache;
};
