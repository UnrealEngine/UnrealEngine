// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RigPhysicsData.h"

#include "PhysicsControlData.h"
#include "PhysicsControlPoseData.h"

#include "Rigs/RigHierarchyComponents.h"

#include "Physics/ImmediatePhysics/ImmediatePhysicsDeclares.h"
#include "Chaos/PBDJointConstraintTypes.h"

#include "RigPhysicsSimulation.generated.h"

class UControlRig;

struct FRigVMDrawInterface;
struct FRigVMExecuteContext;
struct FRigPhysicsSolverComponent;

struct FRigPhysicsCollision;
struct FRigPhysicsDynamics;
struct FRigPhysicsComponent;

#if UE_BUILD_SHIPPING || UE_BUILD_TEST
DECLARE_LOG_CATEGORY_EXTERN(LogRigPhysics, Log, Warning);
#else
DECLARE_LOG_CATEGORY_EXTERN(LogRigPhysics, Log, All);
#endif

//======================================================================================================================
// For internal use only, to keep track of objects we have created
//======================================================================================================================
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

	// The drive works with velocities so we store the previous target transform, and when it was stored.
	UE::PhysicsControl::FPosQuat    PreviousDriveTargetTM;
	// This is stored from the main solver update counter, marking when the previous drive TM was valid.
	uint64                          PreviousDriveTargetUpdateCounter = 0;
};

//======================================================================================================================
// For internal use only, to keep track of controls we have created
//======================================================================================================================
USTRUCT()
struct FRigControlRecord
{
	GENERATED_BODY()

	// Things that are set during instantiation
	ImmediatePhysics::FJointHandle* JointHandle = nullptr;

	// When we have a joint, this is the key for the parent body. Note that the child body component
	// key is stored as the lookup key for the records, so we don't need to duplicate it here.
	FRigComponentKey                ParentBodyComponentKey;

	// Things that are updated as the simulation progresses

	// The control works with velocities so we store the previous target transform, and when it was stored.
	UE::PhysicsControl::FPosQuat    PreviousTargetTM;
	// This is stored from the main solver update counter, marking when the previous target TM was valid.
	uint64                          PreviousTargetUpdateCounter = 0;
};


//======================================================================================================================
// This represents the low level simulation, plus all the objects and controls we make to go in it
//======================================================================================================================
USTRUCT()
struct FRigPhysicsSimulation : public FRigPhysicsSimulationBase
{
public:
	GENERATED_BODY()

	FRigPhysicsSimulation(
		TObjectPtr<UControlRig> InOwningControlRig = nullptr);

	// This will initialise/create the simulation and then create everything we need in it. 
	void Instantiate(const FRigPhysicsSolverComponent* SolverComponent);

	// Integrates the simulation forwards.
	// If DeltaTimeOverride is +ve, then that value is used.
	// If it is zero, then delta time is taken from the execute context
	// If it is negative, then the simulation isn't stepped.
	void StepSimulation(
		const FRigVMExecuteContext&       ExecuteContext, 
		const FRigPhysicsSolverComponent* SolverComponent, 
		const float                       DeltaTimeOverride, 
		const float                       Alpha);

	// Draws shapes etc AND (potentially) enables the low-level Chaos debug draw
	void Draw(
		FRigVMDrawInterface*                    DI,
		const FRigPhysicsSolverSettings&        SolverSettings,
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

	// Creates the low level simulation
	void InitialiseSimulation(const FRigPhysicsSolverComponent* SolverComponent);

	// This collects all the bodies associated with the solver and makes records for them
	void InitialiseBodyRecords(const FRigPhysicsSolverComponent* SolverComponent);

	// This collects all the bodies associated with the solver and makes records for them
	void InitialiseControlRecords(const FRigPhysicsSolverComponent* SolverComponent);

	// Creates collision shapes associated with the solver
	void InstantiateSolverCollision(const FRigPhysicsSolverComponent* SolverComponent);

	// Creates low level physics joints 
	void InstantiatePhysicsJoints(const FRigPhysicsSolverComponent* SolverComponent);

	// Creates low level bodies
	void InstantiatePhysicsBodies(const FRigPhysicsSolverComponent* SolverComponent);

	// Creates low level controls
	void InstantiateControls(const FRigPhysicsSolverComponent* SolverComponent);

	// Returns true if the component is physics, and its solver matches the solver component
	// (directly, or automatically)
	bool ShouldComponentBeInSimulation(
		FRigComponentKey SolverComponentKey, FRigComponentKey ComponentKey) const;

	// Creates an actor with collision. This will by dynamic if Dynamics is valid, or otherwise kinematic
	ImmediatePhysics::FActorHandle* CreateBody(
		const FName                 BodyName,
		const FRigPhysicsCollision& Collision,
		const FRigPhysicsDynamics*  Dynamics,
		const FTransform&           BodyRelSimSpaceTM) const;

	// This releases the actors etc in the simulation, and destroys the simulation, but it doesn't
	// change our records (apart from resetting pointers to actors etc).
	void DestroyPhysicsSimulation();

	void UpdatePrePhysics(
		const FRigVMExecuteContext&       ExecuteContext, 
		const FRigPhysicsSolverComponent* SolverComponent, 
		const float                       DeltaTime, 
		const FSimulationSpaceData&       SimulationSpaceData);

	void UpdateJointPrePhysics(
		FRigBodyRecord&             Record,
		const FRigPhysicsComponent* PhysicsComponent, 
		const URigHierarchy*        Hierarchy, 
		const float                 DeltaTime);

	void UpdatePostPhysics(const FRigPhysicsSolverComponent* SolverComponent, const float Alpha);

	void UpdateBodyPrePhysics(
		const FRigVMExecuteContext& ExecuteContext,
		const FRigPhysicsSolverComponent* SolverComponent,
		const FRigBodyRecord& Record, 
		const FRigPhysicsComponent* PhysicsComponent,
		const FSimulationSpaceData& SimulationSpaceData);

	void InitSimulationSpace(const FTransform& ComponentToWorld, const FTransform& BoneToComponent);

	FSimulationSpaceData UpdateSimulationSpaceStateAndCalculateData(
		const FRigPhysicsSolverComponent* SolverComponent, const float Dt);

	// Returns the simulation space transform, in world space
	FTransform GetSimulationSpaceTransform(const FRigPhysicsSolverSettings& SolverSettings) const;

	// Converts a transform from component space (e.g. coming from the owning control rig) into the
	// simulation space
	FTransform ConvertComponentSpaceTransformToSimSpace(
		const FRigPhysicsSolverSettings& SolverSettings, const FTransform& TM) const;

	// Converts a transform from the simulation space to component space (e.g. for writing back to
	// the owning control rig)
	FTransform ConvertSimSpaceTransformToComponentSpace(
		const FRigPhysicsSolverSettings& SolverSettings, const FTransform& TM) const;

	// Converts a vector specified in world space to the simulation space (e.g. converting gravity)
	FVector ConvertWorldVectorToSimSpaceNoScale(
		const FRigPhysicsSolverSettings& SolverSettings, const FVector& WorldVector) const;

	FTransform ConvertCollisionSpaceTransformToSimSpace(
		const FRigPhysicsSolverSettings& SolverSettings, const FTransform& TM) const;

	ImmediatePhysics::FJointHandle* CreateConstraint(
		ImmediatePhysics::FActorHandle* ChildActorHandle, ImmediatePhysics::FActorHandle* ParentActorHandle);

private:
	TObjectPtr<UControlRig> OwningControlRig;
	FRigComponentKey        PhysicsSolverComponentKey;

	// All the bodies, but in no particular order
	TMap<FRigComponentKey, FRigBodyRecord> BodyRecords;

	// Ordering so that we can traverse from root to leaf bones
	TArray<FRigComponentKey> SortedBodyComponentKeys;

	// All the controls
	TMap<FRigComponentKey, FRigControlRecord> ControlRecords;

	TSharedPtr<ImmediatePhysics::FSimulation> Simulation;

	// Used to store things like collision shapes. May be offset from the origin if collision is in
	// a different space to the simulation.
	ImmediatePhysics::FActorHandle* CollisionActorHandle = nullptr;

	// Used to make controls when they're not attached to another simulated body. Will always be at
	// the origin.
	ImmediatePhysics::FActorHandle* SimulationActorHandle = nullptr;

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

