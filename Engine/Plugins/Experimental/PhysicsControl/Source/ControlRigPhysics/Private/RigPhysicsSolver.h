// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RigPhysicsComponents.h"

#include "Rigs/RigHierarchyDefines.h"
#include "Rigs/RigHierarchyComponents.h"

#include "Physics/ImmediatePhysics/ImmediatePhysicsDeclares.h"

#include "PhysicsControlData.h"
#include "Chaos/PBDJointConstraintTypes.h"

#include "RigPhysicsSolver.generated.h"

class UControlRig;

struct FRigVMDrawInterface;

#if UE_BUILD_SHIPPING || UE_BUILD_TEST
DECLARE_LOG_CATEGORY_EXTERN(LogRigPhysics, Log, Warning);
#else
DECLARE_LOG_CATEGORY_EXTERN(LogRigPhysics, Log, All);
#endif

USTRUCT()
struct FRigBodyRecord
{
	GENERATED_BODY()

	ImmediatePhysics::FActorHandle* ActorHandle = nullptr;
	ImmediatePhysics::FJointHandle* ArticulationJointHandle = nullptr;
	FPhysicsControlModifierData     BodyData;
};

USTRUCT(BlueprintType)
struct FRigPhysicsSolver : public FRigPhysicsSolverBase
{
public:
	GENERATED_BODY()

	FRigPhysicsSolver(
		TObjectPtr<UControlRig>                     InOwningControlRig = nullptr, 
		const FRigPhysicsSolverSettings&            InSolverSettings = FRigPhysicsSolverSettings(),
		const FRigPhysicsSimulationSpaceSettings&   InSimulationSpaceSettings = FRigPhysicsSimulationSpaceSettings());

	void AddBody(FRigComponentKey RigComponentKey);

	void SetBodySparseData(FRigComponentKey RigComponentKey, const FPhysicsControlModifierSparseData& SparseData);

	// This will create all the bodies etc in the simulation
	void Instantiate();

	// Integrates the simulation forwards by DeltaTime
	void StepSimulation(double DeltaTime, const UWorld* DebugWorld);

	void Draw(FRigVMDrawInterface* DI) const;

private:
	// Used by the world-space to simulation-space motion transfer system in Component- or Bone-Space sims
	struct FSimulationSpaceState
	{
		FTransform ComponentTM;
		FTransform BoneRelComponentTM;
		FVector    ComponentLinearVelocity;
		FVector    ComponentAngularVelocity;
		FVector    BoneLinearVelocity;
		FVector    BoneAngularVelocity;
	};
	// Represents the properties of the simulation space
	struct FSimulationSpaceData
	{
		FSimulationSpaceData(const FTransform& TM) : Transform(TM) {}
		// The world transform of the simulation space
		FTransform Transform;
		FVector    LinearVelocity;
		FVector    AngularVelocity;
		FVector    LinearAcceleration;
		FVector    AngularAcceleration;
		FVector    Gravity;
	};

	void InitialiseSimulation();

	// Creates an actor with collision. This will by dynamic if Dynamics is valid, or otherwise kinematic
	ImmediatePhysics::FActorHandle* CreateBody(
		const FRigPhysicsCollision& Collision,
		const FRigPhysicsDynamics*  Dynamics,
		const FTransform&           BodyRelSimSpaceTM) const;

	// This releases the actors etc in the simulation, and destroys the simulation, but it doesn't
	// change our records (apart from resetting pointers to actors etc).
	void DestroyPhysicsSimulation();

	void UpdatePrePhysics(const FSimulationSpaceData& SimulationSpaceData);
	void UpdatePostPhysics();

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

	TArray<ImmediatePhysics::FActorHandle*> AdditionalActorHandles;

	Chaos::FPBDJointSolverSettings ChaosJointSolverSettings;

	FSimulationSpaceState SimulationSpaceState;

	bool bNeedToInstantiate = true;
};

