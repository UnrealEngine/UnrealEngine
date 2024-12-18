// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RigPhysicsData.h"

#include "PhysicsControlData.h"

#include "Rigs/RigHierarchyComponents.h"

#include "Physics/ImmediatePhysics/ImmediatePhysicsDeclares.h"
#include "Chaos/PBDJointConstraintTypes.h"

#include "RigPhysicsSolver.generated.h"

class UControlRig;

struct FRigVMDrawInterface;
struct FRigVMExecuteContext;

struct FRigPhysicsCollision;
struct FRigPhysicsDynamics;

#if UE_BUILD_SHIPPING || UE_BUILD_TEST
DECLARE_LOG_CATEGORY_EXTERN(LogRigPhysics, Log, Warning);
#else
DECLARE_LOG_CATEGORY_EXTERN(LogRigPhysics, Log, All);
#endif

/**
 * For internal use only, to keep track of objects we have created
 */
USTRUCT()
struct FRigBodyRecord
{
	GENERATED_BODY()

	// Things that are set during instantiation
	ImmediatePhysics::FActorHandle* ActorHandle = nullptr;
	ImmediatePhysics::FJointHandle* JointHandle = nullptr;
	// When we have a joint, this is the key for the parent body. Note that the child body component
	// key is stored as the lookup key for the records, so we don't need to duplicate it here.
	FRigComponentKey                ParentBodyComponentKey;

	// Things that are updated as the simulation progresses

	// The target for when this body is kinematic
	FTransform                      KinematicTarget;
	ERigPhysicsKinematicTargetSpace KinematicTargetSpace = ERigPhysicsKinematicTargetSpace::OffsetInBoneSpace;

	// Desired state of the physics body - this will be written to the simulation during UpdatePrePhysics
	FPhysicsControlModifierData     BodyData;

	// The drive works with velocities so we store the previous target transform, and when it was stored.
	FTransform                      PreviousDriveTargetTM;
	// This is stored from the main solver update counter, marking when the previous drive TM was valid.
	uint64                          PreviousDriveTargetUpdateCounter = 0;
};


USTRUCT(BlueprintType)
struct FRigPhysicsSolver : public FRigPhysicsSolverBase
{
public:
	GENERATED_BODY()

	FRigPhysicsSolver(
		TObjectPtr<UControlRig>                   InOwningControlRig = nullptr, 
		const FRigPhysicsSolverSettings&          InSolverSettings = FRigPhysicsSolverSettings(),
		const FRigPhysicsSimulationSpaceSettings& InSimulationSpaceSettings = FRigPhysicsSimulationSpaceSettings());

	// This adds an entry to our records - actual creation will happen at instantiation time
	void AddBody(FRigComponentKey RigComponentKey);

	void SetBodySparseData(FRigComponentKey RigComponentKey, const FPhysicsControlModifierSparseData& SparseData);
	void SetBodyMovementType(FRigComponentKey RigComponentKey, EPhysicsMovementType MovementType);
	void SetBodyCollisionType(FRigComponentKey RigComponentKey, ECollisionEnabled::Type CollisionType);
	void SetBodyGravityMultiplier(FRigComponentKey RigComponentKey, float GravityMultiplier);
	void SetBodyPhysicsBlendWeight(FRigComponentKey RigComponentKey, float PhysicsBlendWeight);
	void SetBodyUseSkeletalAnimation(FRigComponentKey RigComponentKey, bool bUseSkeletalAnimation);
	void SetBodyUpdateKinematicFromSimulation(FRigComponentKey RigComponentKey, bool bUpdateKinematicFromSimulation);

	void SetBodyKinematicTarget(
		FRigComponentKey                RigComponentKey, 
		ERigPhysicsKinematicTargetSpace KinematicTargetSpace, 
		const FTransform&               KinematicTarget);

	// This will initialise/create the simulation and then create everything we need in it. 
	void Instantiate();

	// Integrates the simulation forwards.
	// If DeltaTimeOverride is +ve, then that value is used.
	// If it is zero, then delta time is taken from the execute context
	// If it is negative, then the simulation isn't stepped.
	void StepSimulation(FRigVMExecuteContext& ExecuteContext, const float DeltaTimeOverride, const float Alpha);

	// Draws shapes etc AND (potentially) enables the low-level Chaos debug draw
	void Draw(
		FRigVMDrawInterface*                    DI,
		const FRigPhysicsVisualizationSettings& VisualizationSettings,
		const UWorld*                           DebugWorld) const;

private:
	// Used by the world-space to simulation-space motion transfer system in Component- or
	// Bone-Space sims, and preserved between updates.
	struct FSimulationSpaceState
	{
		FTransform ComponentTM;
		FTransform BoneRelComponentTM;
		FVector    ComponentLinearVelocity;
		FVector    ComponentAngularVelocity;
		FVector    BoneLinearVelocity;
		FVector    BoneAngularVelocity;

		// The world transform of the simulation space
		FTransform SimulationSpaceTM;
		FTransform PrevSimulationSpaceTM;
		FTransform PrevPrevSimulationSpaceTM;
		// The time between SimulationSpaceTM and PrevSimulationSpaceTM
		float      Dt = 1.0f; 
		// The time between PrevSimulationSpaceTM and PrevPrevSimulationSpaceTM
		float      PrevDt = 1.0f;
	};

	// Represents the properties of the simulation space - calculated near the beginning of the update.
	// Note that all these are specified in the simulation space itself
	struct FSimulationSpaceData
	{
		FVector LinearVelocity;
		FVector AngularVelocity;
		FVector LinearAcceleration;
		FVector AngularAcceleration;
		FVector Gravity;
	};

	void InitialiseSimulation();

	void InstantiatePhysicsJoints();

	void InstantiatePhysicsBodies();

	// Creates an actor with collision. This will by dynamic if Dynamics is valid, or otherwise kinematic
	ImmediatePhysics::FActorHandle* CreateBody(
		const FRigPhysicsCollision& Collision,
		const FRigPhysicsDynamics*  Dynamics,
		const FTransform&           BodyRelSimSpaceTM) const;

	// This releases the actors etc in the simulation, and destroys the simulation, but it doesn't
	// change our records (apart from resetting pointers to actors etc).
	void DestroyPhysicsSimulation();

	void UpdatePrePhysics(
		FRigVMExecuteContext& ExecuteContext, const float DeltaTime, const FSimulationSpaceData& SimulationSpaceData);
	void UpdatePostPhysics(const float Alpha);

	void InitSimulationSpace(const FTransform& ComponentToWorld, const FTransform& BoneToComponent);

	FSimulationSpaceData UpdateSimulationSpaceStateAndCalculateData(const float Dt);

	// Returns the simulation space transform, in world space
	FTransform GetSimulationSpaceTransform() const;

	// Converts a transform from component space (e.g. coming from the owning control rig) into the
	// simulation space
	FTransform ConvertComponentSpaceTransformToSimSpace(const FTransform& TM) const;

	// Converts a transform from the simulation space to component space (e.g. for writing back to
	// the owning control rig)
	FTransform ConvertSimSpaceTransformToComponentSpace(const FTransform& TM) const;

	// Converts a vector specified in world space to the simulation space (e.g. converting gravity)
	FVector ConvertWorldVectorToSimSpaceNoScale(const FVector& WorldVector) const;

	FTransform ConvertCollisionSpaceTransformToSimSpace(const FTransform& TM) const;

private:
	TObjectPtr<UControlRig> OwningControlRig;

	TMap<FRigComponentKey, FRigBodyRecord> BodyRecords;
	TSharedPtr<ImmediatePhysics::FSimulation> Simulation;

	FRigPhysicsSolverSettings SolverSettings;
	FRigPhysicsSimulationSpaceSettings SimulationSpaceSettings;

	// Used to store things like collision shapes.
	TArray<ImmediatePhysics::FActorHandle*> AdditionalActorHandles;

	Chaos::FPBDJointSolverSettings ChaosJointSolverSettings;

	FSimulationSpaceState SimulationSpaceState;

	// This is incremented at the end of each simulation step, used to identify when previously
	// calculated values are valid
	// Note that the universe will roll over before a uint64 does
	uint64 UpdateCounter = 0;

	// This will be set to false after instantiation, which can happen manually during construction,
	// or be postponed until there is a simulation step.
	bool bNeedToInstantiate = true;
};

