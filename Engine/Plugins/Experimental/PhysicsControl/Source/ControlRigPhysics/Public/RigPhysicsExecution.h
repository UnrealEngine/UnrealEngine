// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RigPhysicsComponent.h"
#include "RigPhysicsSimulation.h"
#include "PhysicsControlData.h"

#include "Units/Execution/RigUnit_DynamicHierarchy.h"

#include "RigPhysicsExecution.generated.h"

/**
 * Adds a new physics solver as a component on the owner element.
 * Note: This node only runs as part of the construction event.
 */
USTRUCT(meta=(Category = "RigPhysics", NodeColor = "1.0 0.6 0.3", DisplayName="Add Physics Solver Component", Keywords="Construction,Create,New,Simulation,Physics", Varying))
struct CONTROLRIGPHYSICS_API FRigUnit_AddPhysicsSolver : public FRigUnitMutable
{
	GENERATED_BODY()

	RIGVM_METHOD()
	virtual void Execute() override;

	/**
	 * The owner of the newly created component (must be set/valid)
	 */
	UPROPERTY(meta = (Input, BoneName))
	FRigElementKey Owner;

	UPROPERTY(meta = (Output))
	FRigComponentKey PhysicsSolverComponentKey;

	UPROPERTY(meta = (Input))
	FRigPhysicsSolverSettings SolverSettings;

	UPROPERTY(meta = (Input))
	FRigPhysicsSimulationSpaceSettings SimulationSpaceSettings;
};

/**
 * Instantiates all the objects in the physics world. Some properties can't be modified after this happens.
 * Note that it will happen automatically during the first simulation step if it hasn't been explicitly
 * requested. Explicit instantiation allows the timing to be controlled, as allocations etc may cause some
 * delays.
 */
USTRUCT(meta = (Category = "RigPhysics", NodeColor = "1.0 0.6 0.3", DisplayName = "Instantiate physics", Keywords = "Physics"))
struct CONTROLRIGPHYSICS_API FRigUnit_InstantiatePhysics : public FRigUnitMutable
{
	GENERATED_BODY()

	RIGVM_METHOD()
	virtual void Execute() override;

	/*
	 * The solver to relate this new physics element to
	 */
	UPROPERTY(meta = (Input))
	FRigComponentKey PhysicsSolverComponentKey;
};


/**
 * Steps the specified physics solver
 */
USTRUCT(meta = (Category = "RigPhysics", NodeColor = "1.0 0.6 0.3", DisplayName = "Step Physics Solver", Keywords = "Simulate,Physics"))
struct CONTROLRIGPHYSICS_API FRigUnit_StepPhysicsSolver : public FRigUnitMutable
{
	GENERATED_BODY()

	RIGVM_METHOD()
	virtual void Execute() override;

	// The solver to relate this new physics element to
	UPROPERTY(meta = (Input))
	FRigComponentKey PhysicsSolverComponentKey;
	
	// If this is zero, then the execute context time will be used. If this is positive then it will
	// override the delta time. A negative value will prevent the solver from stepping, but there will
	// still be update costs associated with the node.
	UPROPERTY(meta = (Input))
	float DeltaTimeOverride = 0.0f;

	// How much of the simulation is combined with the input bone. This currently happens in
	// component space. Note that the simulation will continue to run, even if alpha = 0
	UPROPERTY(meta = (Input, ClampMin = "0.0", ClampMax = "1.0"))
	float Alpha = 1.0f;

	UPROPERTY(meta = (Input))
	FRigPhysicsVisualizationSettings VisualizationSettings;
};

/**
 * Adds a new physics body as a component on the owner element.
 * Note: This node only runs as part of the construction event.
 */
USTRUCT(meta = (Category = "RigPhysics", NodeColor = "1.0 0.6 0.3", DisplayName = "Add Physics Body Component", Keywords = "Construction,Create,New,Joint,Body,Skeleton,Physics", Varying))
struct CONTROLRIGPHYSICS_API FRigUnit_AddPhysicsBody : public FRigUnitMutable
{
	GENERATED_BODY()

	RIGVM_METHOD()
	virtual void Execute() override;

	/**
	 * The owner of the newly created component (must be set/valid)
	 */
	UPROPERTY(meta = (Input, BoneName))
	FRigElementKey Owner;

	UPROPERTY(meta = (Output))
	FRigComponentKey PhysicsBodyComponentKey;

	/*
	 * The solver to relate this new physics element to
	 */
	UPROPERTY(meta = (Input))
	FRigComponentKey PhysicsSolverComponentKey;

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
	 * The physics joint (typically to its parent) properties of the new physics element
	 */
	UPROPERTY(meta = (Input))
	FRigPhysicsJoint Joint;

	/**
	 * The runtime modifiable data
	 */
	UPROPERTY(meta = (Input))
	FPhysicsControlModifierData BodyData;
};

/**
 * Sets what bone is used as a source transform for the physics body. This is used as a kinematic target, and when
 * initializing the simulation.
 */
USTRUCT(meta = (Category = "RigPhysics", NodeColor = "1.0 0.6 0.3", DisplayName = "Set Source Bone", Keywords = "Physics", Varying))
struct CONTROLRIGPHYSICS_API FRigUnit_HierarchySetPhysicsBodySourceBone : public FRigUnitMutable
{
	GENERATED_BODY()

	RIGVM_METHOD()
	virtual void Execute() override;

	UPROPERTY(meta = (Input))
	FRigComponentKey PhysicsBodyComponentKey;

	UPROPERTY(meta = (Input))
	FRigElementKey SourceBone;
};

/**
 * Sets what bone is targeted by the simulation - i.e. where the simulation output is written to.
 */
USTRUCT(meta = (Category = "RigPhysics", NodeColor = "1.0 0.6 0.3", DisplayName = "Set Target Bone", Keywords = "Physics", Varying))
struct CONTROLRIGPHYSICS_API FRigUnit_HierarchySetPhysicsBodyTargetBone : public FRigUnitMutable
{
	GENERATED_BODY()

	RIGVM_METHOD()
	virtual void Execute() override;

	UPROPERTY(meta = (Input))
	FRigComponentKey PhysicsBodyComponentKey;

	UPROPERTY(meta = (Input))
	FRigElementKey TargetBone;
};


/**
 * Sets all the data on a body - but in a sparse way so you can decide which parameters get applied.
 * Danny TODO - Note that the sparse data does not get displayed correctly, so this is largely 
 * unusable - the flags that enable/disable all end up getting reset if the user attempts to change them.
 */
USTRUCT(meta = (Category = "RigPhysics", NodeColor = "1.0 0.6 0.3", DisplayName = "Set Physics Body Data", Keywords = "Physics", Varying))
struct CONTROLRIGPHYSICS_API FRigUnit_HierarchySetPhysicsBodySparseData : public FRigUnitMutable
{
	GENERATED_BODY()

	RIGVM_METHOD()
	virtual void Execute() override;

	UPROPERTY(meta = (Input))
	FRigComponentKey PhysicsBodyComponentKey;

	UPROPERTY(meta = (Input))
	FPhysicsControlModifierSparseData Data;

	UPROPERTY(meta = (Input))
	bool bInitial = true;
};

/**
 * Sets the kinematic target for a body - note that this won't actually make the body kinematic
 */
USTRUCT(meta = (Category = "RigPhysics", NodeColor = "1.0 0.6 0.3", DisplayName = "Set Kinematic Target", Keywords = "Physics", Varying))
struct CONTROLRIGPHYSICS_API FRigUnit_HierarchySetPhysicsBodyKinematicTarget : public FRigUnitMutable
{
	GENERATED_BODY()

	RIGVM_METHOD()
	virtual void Execute() override;

	UPROPERTY(meta = (Input))
	FRigComponentKey PhysicsBodyComponentKey;

	UPROPERTY(meta = (Input))
	ERigPhysicsKinematicTargetSpace KinematicTargetSpace = ERigPhysicsKinematicTargetSpace::OffsetInBoneSpace;

	UPROPERTY(meta = (Input))
	FTransform KinematicTarget;

	UPROPERTY(meta = (Input))
	bool bInitial = true;
};

/**
 * Sets the movement type for this body. 
 * Danny TODO explain the different between kinematic and static
 */
USTRUCT(meta = (Category = "RigPhysics", NodeColor = "1.0 0.6 0.3", DisplayName = "Set Physics Body Movement Type", Keywords = "Physics", Varying))
struct CONTROLRIGPHYSICS_API FRigUnit_HierarchySetPhysicsBodyMovementType : public FRigUnitMutable
{
	GENERATED_BODY()

	RIGVM_METHOD()
	virtual void Execute() override;

	UPROPERTY(meta = (Input))
	FRigComponentKey PhysicsBodyComponentKey;

	UPROPERTY(meta = (Input))
	EPhysicsMovementType MovementType = EPhysicsMovementType::Simulated;

	UPROPERTY(meta = (Input))
	bool bInitial = true;
};

/**
 * Sets what collision is used for this body
 */
USTRUCT(meta = (Category = "RigPhysics", NodeColor = "1.0 0.6 0.3", DisplayName = "Set Physics Body Collision Type", Keywords = "Physics", Varying))
struct CONTROLRIGPHYSICS_API FRigUnit_HierarchySetPhysicsBodyCollisionType : public FRigUnitMutable
{
	GENERATED_BODY()

	RIGVM_METHOD()
	virtual void Execute() override;

	UPROPERTY(meta = (Input))
	FRigComponentKey PhysicsBodyComponentKey;

	UPROPERTY(meta = (Input))
	TEnumAsByte<ECollisionEnabled::Type> CollisionType = ECollisionEnabled::QueryAndPhysics;

	UPROPERTY(meta = (Input))
	bool bInitial = true;
};

/**
 * Sets the multiplier on gravity that should be applied to the body.
 */
USTRUCT(meta = (Category = "RigPhysics", NodeColor = "1.0 0.6 0.3", DisplayName = "Set Physics Body Gravity Multiplier", Keywords = "Physics", Varying))
struct CONTROLRIGPHYSICS_API FRigUnit_HierarchySetPhysicsBodyGravityMultiplier : public FRigUnitMutable
{
	GENERATED_BODY()

	RIGVM_METHOD()
	virtual void Execute() override;

	UPROPERTY(meta = (Input))
	FRigComponentKey PhysicsBodyComponentKey;

	UPROPERTY(meta = (Input))
	float GravityMultiplier = 1.0f;

	UPROPERTY(meta = (Input))
	bool bInitial = true;
};

/**
 * Controls the amount that the simulation is blended back into the target bones. 
 * Danny TODO implement
 */
USTRUCT(meta = (Category = "RigPhysics", NodeColor = "1.0 0.6 0.3", DisplayName = "Set Physics Body Physics Blend Weight", Keywords = "Physics", Varying))
struct CONTROLRIGPHYSICS_API FRigUnit_HierarchySetPhysicsBodyPhysicsBlendWeight : public FRigUnitMutable
{
	GENERATED_BODY()

	RIGVM_METHOD()
	virtual void Execute() override;

	UPROPERTY(meta = (Input))
	FRigComponentKey PhysicsBodyComponentKey;

	UPROPERTY(meta = (Input))
	float PhysicsBlendWeight = 1.0f;

	UPROPERTY(meta = (Input))
	bool bInitial = true;
};

/**
 * Danny TODO I think this is redundant given the ability to specify the space when kinematic 
 * targets are set. Investigate propagating that into the rest of Physics Control.
 */
USTRUCT(meta = (Category = "RigPhysics", NodeColor = "1.0 0.6 0.3", DisplayName = "Set Physics Body Use Skeletal Animation", Keywords = "Physics", Varying))
struct CONTROLRIGPHYSICS_API FRigUnit_HierarchySetPhysicsBodyUseSkeletalAnimation : public FRigUnitMutable
{
	GENERATED_BODY()

	RIGVM_METHOD()
	virtual void Execute() override;

	UPROPERTY(meta = (Input))
	FRigComponentKey PhysicsBodyComponentKey;

	UPROPERTY(meta = (Input))
	bool bUseSkeletalAnimation = true;

	UPROPERTY(meta = (Input))
	bool bInitial = true;
};

/**
 * If true, then kinematic objects will be written back from simulation to the bones. This only 
 * necessary when either kinematic targets are being used, or when the target bone differs from the source bone.
 * Danny TODO - check the implementation, and also can we auto-calculate this at runtime?
 */
USTRUCT(meta = (Category = "RigPhysics", NodeColor = "1.0 0.6 0.3", DisplayName = "Set Physics Body Update Kinematic From Simulation", Keywords = "Physics", Varying))
struct CONTROLRIGPHYSICS_API FRigUnit_HierarchySetPhysicsBodyUpdateKinematicFromSimulation : public FRigUnitMutable
{
	GENERATED_BODY()

	RIGVM_METHOD()
	virtual void Execute() override;

	UPROPERTY(meta = (Input))
	FRigComponentKey PhysicsBodyComponentKey;

	UPROPERTY(meta = (Input))
	bool bUpdateKinematicFromSimulation = true;

	UPROPERTY(meta = (Input))
	bool bInitial = true;
};


