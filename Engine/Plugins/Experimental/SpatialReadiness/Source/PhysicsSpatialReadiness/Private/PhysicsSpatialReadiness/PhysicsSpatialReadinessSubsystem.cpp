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

FSpatialReadinessHandle UPhysicsSpatialReadinessSubsystem::AddReadinessVolume(const FBox& Bounds, const FString& Description)
{
	if (ensureMsgf(SimCallback, TEXT("Attempted to add readiness volume before sim callback was initialized")))
	{
		return SimCallback->AddReadinessVolume(Bounds, Description);
	}

	// It's a sad day when we've gotta debug this case
	return FSpatialReadinessHandle();
}

bool UPhysicsSpatialReadinessSubsystem::CreateSimCallback()
{
	if (SimCallback)
	{
		DestroySimCallback();
	}

	if (ensureMsgf(SimCallback, TEXT("Tried and failed to destroy existing sim callback so that a new one could be created.")))
	{
		return false;
	}

	if (FPhysScene_Chaos* Scene = GetScene())
	{
		if (Chaos::FPhysicsSolver* Solver = GetSolver())
		{
			SimCallback = Solver->CreateAndRegisterSimCallbackObject_External<FPhysicsSpatialReadinessSimCallback>(static_cast<FChaosScene&>(*Scene));
			if (ensureMsgf(SimCallback, TEXT("Sim callback creation failed")))
			{
				return true;
			}
		}
	}

	return false;
}

bool UPhysicsSpatialReadinessSubsystem::DestroySimCallback()
{
	if (SimCallback)
	{
		if (Chaos::FPhysicsSolver* Solver = GetSolver())
		{
			Solver->UnregisterAndFreeSimCallbackObject_External(SimCallback);
			SimCallback = nullptr;
			return true;
		}
	}

	return false;
}

FPhysScene_Chaos* UPhysicsSpatialReadinessSubsystem::GetScene()
{
	if (UWorld* World = GetWorld())
	{
		if (FPhysScene* Scene = World->GetPhysicsScene())
		{
			return static_cast<FPhysScene_Chaos*>(Scene);
		}
	}
	return nullptr;
}

Chaos::FPhysicsSolver* UPhysicsSpatialReadinessSubsystem::GetSolver()
{
	if (FPhysScene* Scene = GetScene())
	{
		if (Chaos::FPhysicsSolver* Solver = Scene->GetSolver())
		{
			return Solver;
		}
	}

	return nullptr;
}
