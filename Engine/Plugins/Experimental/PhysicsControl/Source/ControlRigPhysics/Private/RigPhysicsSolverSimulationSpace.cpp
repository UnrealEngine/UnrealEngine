// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigPhysicsSolver.h"

#include "Rigs/RigHierarchy.h"
#include "Rigs/RigHierarchyController.h"
#include "ControlRig.h"

#include "Physics/ImmediatePhysics/ImmediatePhysicsActorHandle.h"
#include "Physics/ImmediatePhysics/ImmediatePhysicsJointHandle.h"
#include "Physics/ImmediatePhysics/ImmediatePhysicsSimulation.h"

#include "Physics/Experimental/PhysScene_Chaos.h"
#include "Chaos/ParticleHandle.h"
#include "Chaos/PBDJointConstraints.h"
#include "Chaos/ImplicitObject.h"
#include "Chaos/ShapeInstance.h"
#include "Chaos/Capsule.h"
#include "Chaos/PBDJointConstraintUtilities.h"

#include "PhysicsEngine/BodyInstance.h"
#include "PhysicsEngine/ConstraintInstance.h"
#include "PhysicsEngine/BodySetup.h"

//======================================================================================================================
FORCEINLINE_DEBUGGABLE FTransform GetSpaceTransform(
	ERigPhysicsSimulationSpace Space, const FTransform& ComponentTM, const FTransform& BoneTM)
{
	switch (Space)
	{
	case ERigPhysicsSimulationSpace::Component: return ComponentTM;
	case ERigPhysicsSimulationSpace::World: return FTransform::Identity;
	case ERigPhysicsSimulationSpace::SpaceBone: return BoneTM * ComponentTM;
	default: ensureMsgf(false, TEXT("Unsupported Simulation Space")); return FTransform::Identity;
	}
}

//======================================================================================================================
FTransform FRigPhysicsSolver::GetSimulationSpaceTransform() const
{
	switch (SolverSettings.SimulationSpace)
	{
	case ERigPhysicsSimulationSpace::Component: return SimulationSpaceState.ComponentTM;
	case ERigPhysicsSimulationSpace::World: return FTransform::Identity;
	case ERigPhysicsSimulationSpace::SpaceBone: return SimulationSpaceState.BoneRelComponentTM * SimulationSpaceState.ComponentTM;
	default: ensureMsgf(false, TEXT("Unsupported Simulation Space")); return FTransform::Identity;
	}
}

//======================================================================================================================
FTransform FRigPhysicsSolver::ConvertComponentSpaceTransformToSimSpace(const FTransform& TM) const
{
	switch (SolverSettings.SimulationSpace)
	{
	case ERigPhysicsSimulationSpace::Component: return TM;
	case ERigPhysicsSimulationSpace::World:  return TM * SimulationSpaceState.ComponentTM;
	case ERigPhysicsSimulationSpace::SpaceBone: return TM.GetRelativeTransform(SimulationSpaceState.BoneRelComponentTM);
	default: ensureMsgf(false, TEXT("Unsupported Simulation Space")); return TM;
	}
}

//======================================================================================================================
FTransform FRigPhysicsSolver::ConvertSimSpaceTransformToComponentSpace(const FTransform& TM) const
{
	switch (SolverSettings.SimulationSpace)
	{
	case ERigPhysicsSimulationSpace::Component: return TM;
	case ERigPhysicsSimulationSpace::World:  return TM.GetRelativeTransform(SimulationSpaceState.ComponentTM);
	case ERigPhysicsSimulationSpace::SpaceBone: return TM * SimulationSpaceState.BoneRelComponentTM;
	default: ensureMsgf(false, TEXT("Unsupported Simulation Space")); return TM;
	}
}

//======================================================================================================================
FORCEINLINE_DEBUGGABLE FVector ConvertWorldVectorToSimSpaceNoScale(
	ERigPhysicsSimulationSpace Space, const FVector& WorldVector, 
	const FTransform& ComponentTM, const FTransform& BoneTM)
{
	switch (Space)
	{
	case ERigPhysicsSimulationSpace::Component: return ComponentTM.InverseTransformVectorNoScale(WorldVector);
	case ERigPhysicsSimulationSpace::World: return WorldVector;
	case ERigPhysicsSimulationSpace::SpaceBone:
		return BoneTM.InverseTransformVectorNoScale(ComponentTM.InverseTransformVectorNoScale(WorldVector));
	default: ensureMsgf(false, TEXT("Unsupported Simulation Space")); return WorldVector;
	}
}

//======================================================================================================================
FVector FRigPhysicsSolver::ConvertWorldVectorToSimSpaceNoScale(const FVector& WorldVector) const
{
	switch (SolverSettings.SimulationSpace)
	{
	case ERigPhysicsSimulationSpace::Component: return SimulationSpaceState.ComponentTM.InverseTransformVectorNoScale(WorldVector);
	case ERigPhysicsSimulationSpace::World: return WorldVector;
	case ERigPhysicsSimulationSpace::SpaceBone:
		return SimulationSpaceState.BoneRelComponentTM.InverseTransformVectorNoScale(
			SimulationSpaceState.ComponentTM.InverseTransformVectorNoScale(WorldVector));
	default: ensureMsgf(false, TEXT("Unsupported Simulation Space")); return WorldVector;
	}
}

//======================================================================================================================
FTransform FRigPhysicsSolver::ConvertCollisionSpaceTransformToSimSpace(const FTransform& TM) const
{
	FTransform SimSpaceTM = GetSpaceTransform(
		SolverSettings.SimulationSpace, SimulationSpaceState.ComponentTM, SimulationSpaceState.BoneRelComponentTM);
	FTransform CollisionSpaceTM = GetSpaceTransform(
		SolverSettings.CollisionSpace, SimulationSpaceState.ComponentTM, SimulationSpaceState.BoneRelComponentTM);

	FTransform WorldSpaceTM = TM * CollisionSpaceTM;
	return WorldSpaceTM.GetRelativeTransform(SimSpaceTM);
}

//======================================================================================================================
void FRigPhysicsSolver::InitSimulationSpace(
	const FTransform& ComponentTM,
	const FTransform& BoneRelComponentTM)
{
	SimulationSpaceState.ComponentTM = ComponentTM;
	SimulationSpaceState.BoneRelComponentTM = BoneRelComponentTM;
	SimulationSpaceState.ComponentLinearVelocity = FVector::ZeroVector;
	SimulationSpaceState.ComponentAngularVelocity = FVector::ZeroVector;
	SimulationSpaceState.BoneLinearVelocity = FVector::ZeroVector;
	SimulationSpaceState.BoneAngularVelocity = FVector::ZeroVector;
}

//======================================================================================================================
FVector CalculateAngularVelocity(const FQuat& PrevQ, const FQuat& CurrentQ, float Dt)
{
	const FQuat DeltaQ = (CurrentQ * PrevQ.Inverse()).GetShortestArcWith(FQuat::Identity);
	return DeltaQ.ToRotationVector() / Dt;
}

//======================================================================================================================
// Note - don't use the space conversion functions here as the state won't have been set yet.
FRigPhysicsSolver::FSimulationSpaceData FRigPhysicsSolver::UpdateSimulationSpaceStateAndCalculateData(const float Dt)
{
	URigHierarchy* Hierarchy = OwningControlRig->GetHierarchy();

	if (const USceneComponent* OwningSceneComponent = OwningControlRig->GetOwningSceneComponent())
	{
		SimulationSpaceState.ComponentTM = OwningSceneComponent->GetComponentTransform();
	}
	else 
	{
		SimulationSpaceState.ComponentTM.SetIdentity();
	}

	if (SolverSettings.SimulationSpace == ERigPhysicsSimulationSpace::SpaceBone &&  SolverSettings.SpaceBone.IsValid())
	{
		SimulationSpaceState.BoneRelComponentTM = Hierarchy->GetGlobalTransform(SolverSettings.SpaceBone);
	}

	SimulationSpaceState.PrevDt = SimulationSpaceState.Dt;
	SimulationSpaceState.Dt = Dt;

	SimulationSpaceState.PrevPrevSimulationSpaceTM = SimulationSpaceState.PrevSimulationSpaceTM;
	SimulationSpaceState.PrevSimulationSpaceTM = SimulationSpaceState.SimulationSpaceTM;
	SimulationSpaceState.SimulationSpaceTM = GetSpaceTransform(
		SolverSettings.SimulationSpace, SimulationSpaceState.ComponentTM, SimulationSpaceState.BoneRelComponentTM);

	FSimulationSpaceData SimulationSpaceData;
	SimulationSpaceData.Gravity = ::ConvertWorldVectorToSimSpaceNoScale(
		SolverSettings.SimulationSpace, SolverSettings.Gravity, 
		SimulationSpaceState.ComponentTM, SimulationSpaceState.BoneRelComponentTM);

	if (SolverSettings.SimulationSpace == ERigPhysicsSimulationSpace::World)
	{
		// Danny TODO This is probably redundant unless we support runtime switching of the space
		InitSimulationSpace(SimulationSpaceState.ComponentTM, SimulationSpaceState.BoneRelComponentTM);
		SimulationSpaceData.LinearVelocity = SimulationSpaceSettings.ExternalLinearVelocity;
		SimulationSpaceData.AngularVelocity = SimulationSpaceSettings.ExternalAngularVelocity;
		return SimulationSpaceData;
	}

	// Don't estimate velocities if the timestep is effectively zero - just preserve them
	if (SimulationSpaceState.Dt < SMALL_NUMBER || SimulationSpaceState.PrevDt < SMALL_NUMBER)
	{
		return SimulationSpaceData;
	}

	// We calculate velocities etc in world space first, and then subsequently convert them into
	// simulation space.

	// Note that the velocity/accel calculations are intended to track the world/simulation behavior
	// - not necessarily be the most accurate calculations! For example, we could use one-sided
	// finite difference approximations, but this wouldn't necessarily be correct.

	// World-space component linear velocity and acceleration
	const FVector PrevSpaceLinearVel = Chaos::FVec3::CalculateVelocity(
		SimulationSpaceState.PrevPrevSimulationSpaceTM.GetTranslation(),
		SimulationSpaceState.PrevSimulationSpaceTM.GetTranslation(), SimulationSpaceState.PrevDt);
	SimulationSpaceData.LinearVelocity = Chaos::FVec3::CalculateVelocity(
		SimulationSpaceState.PrevSimulationSpaceTM.GetTranslation(),
		SimulationSpaceState.SimulationSpaceTM.GetTranslation(), SimulationSpaceState.Dt);
	SimulationSpaceData.LinearAcceleration = 
		(SimulationSpaceData.LinearVelocity - PrevSpaceLinearVel) / SimulationSpaceState.Dt;

	// World-space component angular velocity and acceleration
	const FVector PrevSpaceAngularVel = CalculateAngularVelocity(
		SimulationSpaceState.PrevPrevSimulationSpaceTM.GetRotation(),
		SimulationSpaceState.PrevSimulationSpaceTM.GetRotation(), SimulationSpaceState.PrevDt);
	SimulationSpaceData.AngularVelocity = CalculateAngularVelocity(
		SimulationSpaceState.PrevSimulationSpaceTM.GetRotation(),
		SimulationSpaceState.SimulationSpaceTM.GetRotation(), SimulationSpaceState.Dt);
	SimulationSpaceData.AngularAcceleration = 
		(SimulationSpaceData.AngularVelocity - PrevSpaceAngularVel) / SimulationSpaceState.Dt;

	// Apply Z scale
	SimulationSpaceData.LinearVelocity.Z *= SimulationSpaceSettings.VelocityScaleZ;
	SimulationSpaceData.LinearAcceleration.Z *= SimulationSpaceSettings.VelocityScaleZ;

	// Clamped world-space motion of the simulation space
	if (
		(SimulationSpaceSettings.LinearAccelerationThresholdForTeleport > 0 &&
			SimulationSpaceData.LinearAcceleration.SquaredLength() >
			FMath::Square(SimulationSpaceSettings.LinearAccelerationThresholdForTeleport)) ||
		(SimulationSpaceSettings.AngularAccelerationThresholdForTeleport > 0 &&
			SimulationSpaceData.AngularAcceleration.SquaredLength() >
			FMath::Square(SimulationSpaceSettings.AngularAccelerationThresholdForTeleport))
		)
	{
		SimulationSpaceData.LinearVelocity = FVector::ZeroVector;
		SimulationSpaceData.AngularVelocity = FVector::ZeroVector;
		SimulationSpaceData.LinearAcceleration = FVector::ZeroVector;
		SimulationSpaceData.AngularAcceleration = FVector::ZeroVector;
	}
	else
	{
		if (SimulationSpaceSettings.bClampLinearVelocity)
		{
			SimulationSpaceData.LinearVelocity =
				SimulationSpaceData.LinearVelocity.GetClampedToMaxSize(SimulationSpaceSettings.MaxLinearVelocity);
		}
		if (SimulationSpaceSettings.bClampAngularVelocity)
		{
			SimulationSpaceData.AngularVelocity =
				SimulationSpaceData.AngularVelocity.GetClampedToMaxSize(SimulationSpaceSettings.MaxAngularVelocity);
		}
		if (SimulationSpaceSettings.bClampLinearAcceleration)
		{
			SimulationSpaceData.LinearAcceleration =
				SimulationSpaceData.LinearAcceleration.GetClampedToMaxSize(SimulationSpaceSettings.MaxLinearAcceleration);
		}
		if (SimulationSpaceSettings.bClampAngularAcceleration)
		{
			SimulationSpaceData.AngularAcceleration =
				SimulationSpaceData.AngularAcceleration.GetClampedToMaxSize(SimulationSpaceSettings.MaxAngularAcceleration);
		}
	}

	SimulationSpaceData.LinearVelocity += SimulationSpaceSettings.ExternalLinearVelocity;
	SimulationSpaceData.AngularVelocity += SimulationSpaceSettings.ExternalAngularVelocity;

	// Transform world-space motion into simulation space Danny TODO note that this matches the code
	// in RBAN, and is doing what the interface requires (i.e. movement of the space in the space of
	// the space!). However, the resultant motion is incorrect for rotation of the space.
	SimulationSpaceData.LinearVelocity =
		SimulationSpaceState.SimulationSpaceTM.InverseTransformVector(SimulationSpaceData.LinearVelocity);
	SimulationSpaceData.AngularVelocity =
		SimulationSpaceState.SimulationSpaceTM.InverseTransformVector(SimulationSpaceData.AngularVelocity);
	SimulationSpaceData.LinearAcceleration =
		SimulationSpaceState.SimulationSpaceTM.InverseTransformVector(SimulationSpaceData.LinearAcceleration);
	SimulationSpaceData.AngularAcceleration =
		SimulationSpaceState.SimulationSpaceTM.InverseTransformVector(SimulationSpaceData.AngularAcceleration);

	return SimulationSpaceData;
}
