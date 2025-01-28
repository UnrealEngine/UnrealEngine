// Copyright Epic Games, Inc. All Rights Reserved.

#include "PhysicsSpatialReadinessSubsystem.h"
#include "Engine/World.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "PBDRigidsSolver.h"

using namespace Chaos;

bool UPhysicsSpatialReadinessSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	// TODO: Where should the setting for this exist? Is it enough
	//       to just not load the physics readiness module if we don't
	//       want to use it?
	return true;
}

void UPhysicsSpatialReadinessSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	CreateSimCallback();
}

void UPhysicsSpatialReadinessSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
}

void UPhysicsSpatialReadinessSubsystem::Deinitialize()
{
	DestroySimCallback();
	Super::Deinitialize();
}

FUnreadyVolumeHandle UPhysicsSpatialReadinessSubsystem::AddUnreadyVolume(const FBox& AABB, const FString& Description)
{
	/*
	* TODO:
	* - Create geometry particle for unready volume
	* - Add particle to list of unready particles in sim callback
	* - Add particle to our internal array of unready particles at first free index
	* - Return the index that the particle was stored at as the "handle" to the volume
	*/
	return FUnreadyVolumeHandle();
}

void UPhysicsSpatialReadinessSubsystem::RemoveUnreadyVolume(FUnreadyVolumeHandle Handle)
{
	/*
	* TODO:
	* - Destroy geometry particle corresponding to volume handle
	* - Free index
	*/
}

bool UPhysicsSpatialReadinessSubsystem::CreateSimCallback()
{
	// In case we already have one, destroy it
	DestroySimCallback();

	if (SimCallback == nullptr)
	{
		if (UWorld* World = GetWorld())
		{
			if (FPhysScene* PhysScene = World->GetPhysicsScene())
			{
				if (FPhysicsSolverBase* Solver = PhysScene->GetSolver())
				{
					SimCallback = Solver->CreateAndRegisterSimCallbackObject_External<FPhysicsSpatialReadinessSimCallback>();
					return true;
				}
			}
		}
	}

	return false;
}

bool UPhysicsSpatialReadinessSubsystem::DestroySimCallback()
{
	if (SimCallback != nullptr)
	{
		if (UWorld* World = GetWorld())
		{
			if (FPhysScene* PhysScene = World->GetPhysicsScene())
			{
				if (FPhysicsSolverBase* Solver = PhysScene->GetSolver())
				{
					Solver->UnregisterAndFreeSimCallbackObject_External(SimCallback);
					SimCallback = nullptr;
					return true;
				}
			}
		}
	}

	return false;
}
