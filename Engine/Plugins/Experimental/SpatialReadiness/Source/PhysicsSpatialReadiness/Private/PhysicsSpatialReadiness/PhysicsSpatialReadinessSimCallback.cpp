// Copyright Epic Games, Inc. All Rights Reserved.

#include "PhysicsSpatialReadinessSimCallback.h"
#include "PhysicsProxy/SingleParticlePhysicsProxy.h"
#include "Chaos/ChaosEngineInterface.h"
#include "Chaos/ChaosScene.h"
#include "Chaos/MidPhaseModification.h"
#include "Chaos/ParticleHandle.h"
#include "SpatialReadinessHandle.h"
#include "PBDRigidsSolver.h"
#include "Chaos/PBDRigidsEvolutionGBF.h"
#include "Physics/PhysicsFiltering.h"

using namespace Chaos;

FSpatialReadinessHandle FPhysicsSpatialReadinessSimCallback::AddReadinessVolume(const FBox& Bounds, const FString& Description)
{
	return SpatialReadiness.CreateHandle(Bounds, Description);
}

FPBDRigidsEvolution* FPhysicsSpatialReadinessSimCallback::GetEvolution()
{
	if (FPBDRigidsSolver* MySolver = static_cast<FPBDRigidsSolver*>(GetSolver()))
	{
		return MySolver->GetEvolution();
	}

	return nullptr;
}

int32 FPhysicsSpatialReadinessSimCallback::AddUnreadyVolume_GT(const FBox& Bounds, const FString& Description)
{
	// Get a pointer to the input struct - if this is null just cancel. If we create a
	// particle without the input, then we'll lose track of it.
	FPhysicsSpatialReadinessSimCallbackInput* SimInputPtr = GetProducerInputData_External();
	if (!ensureMsgf(SimInputPtr, TEXT("Failed to access sim callback object input")))
	{
		return INDEX_NONE;
	}
	FPhysicsSpatialReadinessSimCallbackInput& SimInput = *SimInputPtr;

	// Create a box implicit geometry from the bounds
	const FVec3 BoxCenter = (Bounds.Min + Bounds.Max) * .5f;
	const FVec3 BoxHalfExtent = Bounds.Max - Bounds.Min;
	Chaos::FImplicitObjectPtr BoxGeom = MakeImplicitObjectPtr<TBox<FReal, 3>>(-BoxHalfExtent, BoxHalfExtent);

	// Create a new static particle to represent the volume
	FActorCreationParams Params;
	Params.bSimulatePhysics = false;
	Params.bStatic = true;
	Params.InitialTM = FTransform(FQuat::Identity, BoxCenter);
	Params.Scene = &PhysicsScene;
	FSingleParticlePhysicsProxy* ParticleProxy = nullptr;
	FChaosEngineInterface::CreateActor(Params, ParticleProxy);
	if (!ensureMsgf(ParticleProxy, TEXT("Failed to create new particle proxy")))
	{
		return INDEX_NONE;
	}
	FRigidBodyHandle_External& ParticleHandle = ParticleProxy->GetGameThreadAPI();

	// Create collision response container
	FCollisionResponseContainer CollisionResponse;
	CollisionResponse.SetAllChannels(ECollisionResponse::ECR_Block);

	// Create collision filter data for the particle
	FCollisionFilterData QueryFilterData, SimFilterData;
	CreateShapeFilterData(
		/* MyChannel */            static_cast<uint8>(ECollisionChannel::ECC_WorldStatic),
		/* MaskFilter */           FMaskFilter(0),
		/* SourceObjectID */       0,
		/* ResponseToChannels */   CollisionResponse,
		/* ComponentID */          0,
		/* BodyIndex */            0,
		/* OutQueryData */         QueryFilterData,
		/* OutSimData */           SimFilterData,
		/* bEnableCCD */           true,
		/* bEnableContactNotify */ false,
		/* bStaticShape */         true);

	// Make the geometry
	ParticleHandle.SetGeometry(BoxGeom);
	ParticleHandle.SetShapeSimCollisionEnabled(0, true);
	ParticleHandle.SetShapeQueryCollisionEnabled(0, false);
	ParticleHandle.SetShapeSimData(0, SimFilterData);
	ParticleHandle.ShapesArray()[0]->SetIsProbe(true);
#if CHAOS_DEBUG_NAME
	ParticleHandle.SetDebugName(MakeShared<FString>(TEXT("Unready Volume")));
#endif

	// Add the new particle to the scene
	TArray<FPhysicsActorHandle> Actors = { ParticleProxy };
	PhysicsScene.AddActorsToScene_AssumesLocked(Actors);

	// Save the proxy in our list of GT particles
	const int32 ParticleIndex = UnreadyVolumeParticles_GT.Add(ParticleProxy);

	// Queue up the particle proxy for processing on PT
	SimInput.UnreadyVolumesToAdd.Add(ParticleProxy);
	SimInput.UnreadyVolumesToRemove.Remove(ParticleProxy);

	return ParticleIndex;
}

void FPhysicsSpatialReadinessSimCallback::RemoveUnreadyVolume_GT(int32 UnreadyVolumeIndex)
{
	if (!ensureMsgf(UnreadyVolumeParticles_GT.IsValidIndex(UnreadyVolumeIndex), TEXT("Trying to remove unready volume whose index is not being tracked")))
	{
		return;
	}

	// Get the proxy associated with this index
	FSingleParticlePhysicsProxy* ParticleProxy = UnreadyVolumeParticles_GT[UnreadyVolumeIndex];
	if (!ensureMsgf(ParticleProxy, TEXT("Particle proxy associated with unready volume index was null")))
	{
		return;
	}
	
	// Free the index in our GT tracker
	UnreadyVolumeParticles_GT.RemoveAt(UnreadyVolumeIndex);

	// Tell the PT to remove it's tracking of this proxy as well
	FPhysicsSpatialReadinessSimCallbackInput* SimInput = GetProducerInputData_External();
	if (ensureMsgf(SimInput, TEXT("Failed to access sim input data")))
	{
		SimInput->UnreadyVolumesToRemove.Add(ParticleProxy);
		SimInput->UnreadyVolumesToAdd.Remove(ParticleProxy);
	}

	// Delete the particle
	FChaosEngineInterface::ReleaseActor(ParticleProxy, &PhysicsScene);
}

void FPhysicsSpatialReadinessSimCallback::FreezeParticles_PT()
{
	FPBDRigidsEvolution* Evolution = GetEvolution();
	if (!ensureMsgf(Evolution, TEXT("Attempted to freeze particle, but had no evolution")))
	{
		return;
	}

	for (FPBDRigidParticleHandle* RigidParticle : UnreadyRigidParticles_PT)
	{
		const EObjectStateType ObjectState = RigidParticle->ObjectState();
		if (ObjectState == EObjectStateType::Static)
		{
			return;
		}

		// Get the geometry particle
		FGeometryParticleHandle* GeometryParticle = RigidParticle;

		// Cache the current object state
		ParticleDataCache_PT.Add({ GeometryParticle, ObjectState });

		// Set the object state to static
		Evolution->SetParticleObjectState(RigidParticle, EObjectStateType::Static);
	}
}

void FPhysicsSpatialReadinessSimCallback::UnFreezeParticles_PT()
{
	FPBDRigidsEvolution* Evolution = GetEvolution();
	if (!ensureMsgf(Evolution, TEXT("Attempted to un-freeze particles, but had no evolution")))
	{
		return;
	}

	// For each particle that we froze, unfreeze it
	for (TPair<FGeometryParticleHandle*, EObjectStateType>& ParticleData : ParticleDataCache_PT)
	{
		FPBDRigidParticleHandle* RigidParticle = ParticleData.Key->CastToRigidParticle();
		if (RigidParticle == nullptr)
		{
			continue;
		}

		// Restore the object state of this particle
		Evolution->SetParticleObjectState(RigidParticle, ParticleData.Value);
	}

	// Clear the array
	ParticleDataCache_PT.Reset();
}

void FPhysicsSpatialReadinessSimCallback::OnPreSimulate_Internal()
{
	// Process inputs we may have gotten from the game thread
	if (const FPhysicsSpatialReadinessSimCallbackInput* Input = GetConsumerInput_Internal())
	{
		// Process additions
		for (FSingleParticlePhysicsProxy* ParticleProxy : Input->UnreadyVolumesToAdd)
		{
			UnreadyVolumeParticles_PT.Add(ParticleProxy);
		}

		// Process removals
		for (FSingleParticlePhysicsProxy* ParticleProxy : Input->UnreadyVolumesToRemove)
		{
			UnreadyVolumeParticles_PT.Remove(ParticleProxy);
		}
	}
}

void FPhysicsSpatialReadinessSimCallback::OnMidPhaseModification_Internal(FMidPhaseModifierAccessor& Accessor)
{
	// Clear the list of unready particles
	UnreadyRigidParticles_PT.Reset();

	// Go through every unready volume
	for (FSingleParticlePhysicsProxy* UnreadyProxy : UnreadyVolumeParticles_PT)
	{
		if (UnreadyProxy->GetMarkedDeleted())
		{
			continue;
		}

		FGeometryParticleHandle* UnreadyVolume = UnreadyProxy->GetHandle_LowLevel();
		if (UnreadyVolume == nullptr)
		{
			continue;
		}

		// Go through every mid-phase which involves this volume
		for (FMidPhaseModifier& MidPhase : Accessor.GetMidPhases(UnreadyVolume))
		{
			// Get the particle that is not the unready volume
			FGeometryParticleHandle* GeometryParticle = MidPhase.GetOtherParticle(UnreadyVolume);
			if (GeometryParticle == nullptr)
			{
				continue;
			}

			FPBDRigidParticleHandle* RigidParticle = GeometryParticle->CastToRigidParticle();
			if (RigidParticle == nullptr)
			{
				continue;
			}

			// Add the particle to the list of particles to freeze
			UnreadyRigidParticles_PT.Add(RigidParticle);

			// Disable the midphase
			MidPhase.Disable();
		}
	}
}

void FPhysicsSpatialReadinessSimCallback::OnPreIntegrate_Internal()
{
	FreezeParticles_PT();
}

void FPhysicsSpatialReadinessSimCallback::OnPostIntegrate_Internal()
{
	UnFreezeParticles_PT();
}
