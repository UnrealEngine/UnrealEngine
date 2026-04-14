// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RigDynamicsExecution.h"
#include "RigDynamicsSolverComponent.h"
#include "RigDynamicsParticleComponent.h"
#include "RigDynamicsColliderComponent.h"

#include "RigDynamicsExecutionHelpers.generated.h"

#define UE_API CONTROLRIGDYNAMICS_API

//======================================================================================================================
USTRUCT(BlueprintType)
struct FRigDynamicsColliderCollectionWithKey
{
	GENERATED_BODY()

	// The bone that owns the colliders
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Shapes)
	FRigElementKey Owner = FRigElementKey(TEXT(""), ERigElementType::Bone);

	// The collider properties
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Shapes, meta = (ShowOnlyInnerProperties))
	FRigDynamicsColliderCollection ColliderCollection;
};


//======================================================================================================================
// Spawns a new dynamics chain (or chains)
// Note: This node only runs as part of the construction event.
USTRUCT(meta = (DisplayName = "Spawn Dynamics Chains", Keywords = "Add,Construction,Create,New,Simulation", Varying))
struct FRigUnit_SpawnDynamicsChains : public FRigUnit_DynamicsBaseMutable
{
	GENERATED_BODY()

	RIGVM_METHOD()
	UE_API virtual void Execute() override;

	FRigUnit_SpawnDynamicsChains()
	{
		RootBones.Add(FRigElementKey(TEXT(""), ERigElementType::Bone));
		ParticleProperties.GravityMultiplier = 0.0f;
	}

	// An array of root bones. Each one of these will start a chain, which includes all its children/descendants
	UPROPERTY(meta = (Input, BoneName))
	TArray<FRigElementKey> RootBones;

	// An array of bones that will terminate the chain search. Terminator bones will (if part of a
	// chain) have particles created, but their children will not.
	UPROPERTY(meta = (Input))
	TArray<FRigElementKey> ChainTerminatorBones;

	// Additional bones to be included
	UPROPERTY(meta = (Input))
	TArray<FRigElementKey> ExtraBones;

	// Particle properties
	UPROPERTY(meta = (Input))
	FRigDynamicsParticleProperties ParticleProperties;

	// Additional Colliders that track the incoming animation
	UPROPERTY(meta = (Input))
	TArray<FRigDynamicsColliderCollectionWithKey> Colliders;

	// The element that stores the solver. If this doesn't exist, the components will be created,
	// but not be assigned to any solver
	UPROPERTY(meta = (Input))
	FRigElementKey SolverElementKey = FRigElementKey(TEXT("Root"), ERigElementType::Bone);

	// The name of the solver component. If this refers to a solver component that already exists,
	// it will be used. Otherwise, a new solver component will be created, using the SolverSettings.
	UPROPERTY(meta = (Input))
	FName SolverComponentName = FRigDynamicsSolverComponent::GetDefaultName();

	// Solver settings, if creating a solver
	UPROPERTY(meta = (Input))
	FRigDynamicsSolverSettings SolverSettings;

	// Simulation space settings, if creating a solver
	UPROPERTY(meta = (Input))
	FRigDynamicsSimulationSpaceSettings SimulationSpaceSettings;

	// The particle component keys that were created
	UPROPERTY(meta = (Output))
	TArray<FRigComponentKey> ParticleComponentKeys;

	// The collider component keys that were created
	UPROPERTY(meta = (Output))
	TArray<FRigComponentKey> ColliderComponentKeys;

	// The solver component key that was used or created
	UPROPERTY(meta = (Output))
	FRigComponentKey SolverComponentKey;
};

//======================================================================================================================
// Imports collision from a physics asset and assigns it as colliders in the dynamics system
USTRUCT(meta = (DisplayName = "Import Dynamics Colliders From Physics Asset", Keywords = "Construction,Create,New", Varying))
struct FRigUnit_HierarchyImportDynamicsCollidersFromPhysicsAsset : public FRigUnit_DynamicsBaseMutable
{
	GENERATED_BODY()

	RIGVM_METHOD()
	UE_API virtual void Execute() override;

	// Solver to add the colliders to
	UPROPERTY(meta = (Input))
	FRigComponentKey DynamicsSolverComponentKey = FRigComponentKey(
		FRigElementKey(TEXT("Root"), ERigElementType::Bone), FRigDynamicsSolverComponent::GetDefaultName());

	// The physics asset to import colliders from
	UPROPERTY(meta = (Input))
	TObjectPtr<UPhysicsAsset> PhysicsAsset;

	// If this is empty, then all bones with bodies in the physics asset will be created. Otherwise
	// only bodies that relate to the specified bones will be created.
	UPROPERTY(meta = (Input))
	TArray<FName> BoneMask;

	// The dynamics collider component keys that were created
	UPROPERTY(meta = (Output))
	TArray<FRigComponentKey> DynamicsColliderComponentKeys;
};


#undef UE_API
