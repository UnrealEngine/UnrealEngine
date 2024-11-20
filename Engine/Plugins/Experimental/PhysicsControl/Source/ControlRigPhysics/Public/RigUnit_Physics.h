// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Units/Execution/RigUnit_DynamicHierarchy.h"
#include "RigPhysicsComponents.h"
#include "PhysicsControlData.h"

#include "RigUnit_Physics.generated.h"

/**
 * Adds a new physics solver to the hierarchy
 * Note: This node only runs as part of the construction event.
 */
USTRUCT(meta=(DisplayName="Spawn Physics Solver", Keywords="Construction,Create,New,Simulation,Physics", Varying))
struct CONTROLRIGPHYSICS_API FRigUnit_HierarchyAddPhysicsSolver : public FRigUnit_DynamicHierarchyBaseMutable
{
	GENERATED_BODY()

	FRigUnit_HierarchyAddPhysicsSolver()
	{
		Name = TEXT("Solver");
		SolverID = FRigPhysicsSolverID();
	}

	/*
	 * The name of the new solver to add
	 */
	UPROPERTY(meta = (Input))
	FName Name;

	UPROPERTY(meta = (Input))
	FRigPhysicsSolverSettings SolverSettings;

	UPROPERTY(meta = (Input))
	FRigPhysicsSimulationSpaceSettings SimulationSpaceSettings;

	/*
	 * The identifier of the solver
	 */
	UPROPERTY(meta = (Output))
	FRigPhysicsSolverID SolverID;

	RIGVM_METHOD()
	virtual void Execute() override;
};

USTRUCT(meta = (DisplayName = "Set Source Bone", Keywords = "Physics", Varying))
struct CONTROLRIGPHYSICS_API FRigUnit_HierarchySetPhysicsBodySourceBone : public FRigUnit_DynamicHierarchyBaseMutable
{
	GENERATED_BODY()

	RIGVM_METHOD()
	virtual void Execute() override;

	UPROPERTY(meta = (Input))
	FRigComponentKey PhysicsBody;

	UPROPERTY(meta = (Input))
	FRigElementKey SourceBone;
};

USTRUCT(meta = (DisplayName = "Set Target Bone", Keywords = "Physics", Varying))
struct CONTROLRIGPHYSICS_API FRigUnit_HierarchySetPhysicsBodyTargetBone : public FRigUnit_DynamicHierarchyBaseMutable
{
	GENERATED_BODY()

	RIGVM_METHOD()
	virtual void Execute() override;

	UPROPERTY(meta = (Input))
	FRigComponentKey PhysicsBody;

	UPROPERTY(meta = (Input))
	FRigElementKey TargetBone;
};


USTRUCT(meta = (DisplayName = "Set Physics Body Data", Keywords = "Physics", Varying))
struct CONTROLRIGPHYSICS_API FRigUnit_HierarchySetPhysicsBodySparseData : public FRigUnit_DynamicHierarchyBaseMutable
{
	GENERATED_BODY()

	RIGVM_METHOD()
	virtual void Execute() override;

	UPROPERTY(meta = (Input))
	FRigComponentKey PhysicsBody;

	/*
	 * The initial global transform of the spawned element
	 */
	UPROPERTY(meta = (Input))
	FPhysicsControlModifierSparseData Data;
};

/**
 * Adds a new physics body to the hierarchy, which should be a child of a regular animation joint.
 * Note: This node only runs as part of the construction event.
 */
USTRUCT(meta=(DisplayName="Add Physics Body Component", Keywords="Construction,Create,New,Joint,Body,Skeleton,Physics", Varying))
struct CONTROLRIGPHYSICS_API FRigUnit_AddPhysicsBody : public FRigUnitMutable
{
	GENERATED_BODY()

	FRigUnit_AddPhysicsBody()
	{
		Item = FRigElementKey();
		Result = FRigComponentKey();
		SolverID = FRigPhysicsSolverID();
	}

	RIGVM_METHOD()
	virtual void Execute() override;

	UPROPERTY(meta = (Input))
	FRigElementKey Item;

	UPROPERTY(meta = (Output))
	FRigComponentKey Result;

	/*
	 * The solver to relate this new physics element to
	 */
	UPROPERTY(meta = (Input))
	FRigPhysicsSolverID SolverID;

	/*
	 * The dynamics properties of the new physics element
	 */
	UPROPERTY(meta = (Input))
	FRigPhysicsDynamics Dynamics;

	/*
	 * The collision properties of the new physics element
	 */
	UPROPERTY(meta = (Input))
	FRigPhysicsCollision Collision;

	/**
	 * The articulation properties of the new physics element
	 */
	UPROPERTY(meta = (Input))
	FRigPhysicsArticulation Articulation;

	/**
	 * The runtime modifiable data
	 */
	UPROPERTY(meta = (Input))
	FPhysicsControlModifierData BodyData;
};

/**
 * Instantiates all the objects in the physics world. Some properties can't be modified after this happens.
 * Note that it will happen automatically during the first simulation step if it hasn't been explicitly
 * requested. Explicit instantiation allows the timing to be controlled, as allocations etc may cause some
 * delays.
 */
USTRUCT(meta = (DisplayName = "Instantiate physics", Keywords = "Physics"))
struct CONTROLRIGPHYSICS_API FRigUnit_InstantiatePhysics : public FRigUnitMutable
{
	GENERATED_BODY()

	RIGVM_METHOD()
	virtual void Execute() override;

	/*
	 * The solver to relate this new physics element to
	 */
	UPROPERTY(meta = (Input))
	FRigPhysicsSolverID SolverID;
};


/**
 * Steps the specified physics solver
 */
USTRUCT(meta = (DisplayName = "Step Physics Solver", Keywords = "Simulate,Physics"))
struct CONTROLRIGPHYSICS_API FRigUnit_StepPhysicsSolver : public FRigUnitMutable
{
	GENERATED_BODY()

	FRigUnit_StepPhysicsSolver()
	{
		DeltaTimeOverride = -1.0f;
	}

	RIGVM_METHOD()
	virtual void Execute() override;

	/*
	 * The solver to relate this new physics element to
	 */
	UPROPERTY(meta = (Input))
	FRigPhysicsSolverID SolverID;

	/*
	 * Normally the execute context time will be used, but if this is positive then it will override it.
	 */
	UPROPERTY(meta = (Input))
	float DeltaTimeOverride;
};


