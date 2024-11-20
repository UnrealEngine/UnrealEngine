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
	case ERigPhysicsSimulationSpace::ComponentSpace: return ComponentTM;
	case ERigPhysicsSimulationSpace::WorldSpace: return FTransform::Identity;
	case ERigPhysicsSimulationSpace::BoneSpace: return BoneTM * ComponentTM;
	default: ensureMsgf(false, TEXT("Unsupported Simulation Space")); return FTransform::Identity;
	}
}

//======================================================================================================================
FTransform FRigPhysicsSolver::GetSimulationSpaceTransform() const
{
	switch (SolverSettings.SimulationSpace)
	{
	case ERigPhysicsSimulationSpace::ComponentSpace: return SimulationSpaceState.ComponentTM;
	case ERigPhysicsSimulationSpace::WorldSpace: return FTransform::Identity;
	case ERigPhysicsSimulationSpace::BoneSpace: return SimulationSpaceState.BoneRelComponentTM * SimulationSpaceState.ComponentTM;
	default: ensureMsgf(false, TEXT("Unsupported Simulation Space")); return FTransform::Identity;
	}
}

//======================================================================================================================
FTransform FRigPhysicsSolver::ConvertComponentSpaceTransformToSimSpace(const FTransform& TM) const
{
	switch (SolverSettings.SimulationSpace)
	{
	case ERigPhysicsSimulationSpace::ComponentSpace: return TM;
	case ERigPhysicsSimulationSpace::WorldSpace:  return TM * SimulationSpaceState.ComponentTM;
	case ERigPhysicsSimulationSpace::BoneSpace: return TM.GetRelativeTransform(SimulationSpaceState.BoneRelComponentTM);
	default: ensureMsgf(false, TEXT("Unsupported Simulation Space")); return TM;
	}
}

//======================================================================================================================
FTransform FRigPhysicsSolver::ConvertSimSpaceTransformToComponentSpace(const FTransform& TM) const
{
	switch (SolverSettings.SimulationSpace)
	{
	case ERigPhysicsSimulationSpace::ComponentSpace: return TM;
	case ERigPhysicsSimulationSpace::WorldSpace:  return TM.GetRelativeTransform(SimulationSpaceState.ComponentTM);
	case ERigPhysicsSimulationSpace::BoneSpace: return TM * SimulationSpaceState.BoneRelComponentTM;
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
	case ERigPhysicsSimulationSpace::ComponentSpace: return ComponentTM.InverseTransformVectorNoScale(WorldVector);
	case ERigPhysicsSimulationSpace::WorldSpace: return WorldVector;
	case ERigPhysicsSimulationSpace::BoneSpace:
		return BoneTM.InverseTransformVectorNoScale(ComponentTM.InverseTransformVectorNoScale(WorldVector));
	default: ensureMsgf(false, TEXT("Unsupported Simulation Space")); return WorldVector;
	}
}

//======================================================================================================================
FVector FRigPhysicsSolver::ConvertWorldVectorToSimSpaceNoScale(const FVector& WorldVector) const
{
	switch (SolverSettings.SimulationSpace)
	{
	case ERigPhysicsSimulationSpace::ComponentSpace: return SimulationSpaceState.ComponentTM.InverseTransformVectorNoScale(WorldVector);
	case ERigPhysicsSimulationSpace::WorldSpace: return WorldVector;
	case ERigPhysicsSimulationSpace::BoneSpace:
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
// Note - don't use the space conversion functions here as the state won't have been set yet.
FRigPhysicsSolver::FSimulationSpaceData FRigPhysicsSolver::UpdateSimulationSpaceStateAndCalculateData(const float Dt)
{
	URigHierarchy* Hierarchy = OwningControlRig->GetHierarchy();

	FTransform ComponentTM;
	if (const USceneComponent* OwningSceneComponent = OwningControlRig->GetOwningSceneComponent())
	{
		ComponentTM = OwningSceneComponent->GetComponentTransform();
	}

	FTransform BoneRelComponentTM;
	if (SolverSettings.SpaceBone.IsValid())
	{
		BoneRelComponentTM = Hierarchy->GetGlobalTransform(SolverSettings.SpaceBone);
	}

	FSimulationSpaceData SimulationSpaceData(GetSpaceTransform(
		SolverSettings.SimulationSpace, ComponentTM, BoneRelComponentTM));

	// Note that this depends on the simulation space having been calculated
	SimulationSpaceData.Gravity = ::ConvertWorldVectorToSimSpaceNoScale(
		SolverSettings.SimulationSpace, SolverSettings.Gravity, ComponentTM, BoneRelComponentTM);

	if (SolverSettings.SimulationSpace == ERigPhysicsSimulationSpace::WorldSpace)
	{
		InitSimulationSpace(ComponentTM, BoneRelComponentTM);
		SimulationSpaceData.LinearVelocity = SimulationSpaceSettings.ExternalLinearVelocity;
		SimulationSpaceData.AngularVelocity = SimulationSpaceSettings.ExternalAngularVelocity;
		return SimulationSpaceData;
	}

	// Don't estimate velocities if the timestep is effectively zero - just preserve them
	if (Dt < SMALL_NUMBER)
	{
		SimulationSpaceState.ComponentTM = ComponentTM;
		SimulationSpaceState.BoneRelComponentTM = BoneRelComponentTM;
		return SimulationSpaceData;
	}

	FVector CompLinVel = (ComponentTM.GetTranslation() - SimulationSpaceState.ComponentTM.GetTranslation()) / Dt;
	FVector CompAngVel = (ComponentTM.GetRotation() * SimulationSpaceState.ComponentTM.GetRotation().Inverse()).
		GetShortestArcWith(FQuat::Identity).ToRotationVector() / Dt;
	FVector CompLinAcc = (CompLinVel - SimulationSpaceState.ComponentLinearVelocity) / Dt;
	FVector CompAngAcc = (CompAngVel - SimulationSpaceState.ComponentAngularVelocity) / Dt;
	SimulationSpaceState.ComponentTM = ComponentTM;
	SimulationSpaceState.ComponentLinearVelocity = CompLinVel;
	SimulationSpaceState.ComponentAngularVelocity = CompAngVel;

	if (SolverSettings.SimulationSpace == ERigPhysicsSimulationSpace::ComponentSpace)
	{
		// Danny TODO this per-component scaling needs to be done in the right space
		CompLinVel *= SimulationSpaceSettings.MovementScale;
		CompLinAcc *= SimulationSpaceSettings.MovementScale;

		SimulationSpaceData.LinearVelocity = CompLinVel.GetClampedToMaxSize(SimulationSpaceSettings.MaxLinearVelocity) + 
			SimulationSpaceSettings.ExternalLinearVelocity;
		SimulationSpaceData.AngularVelocity = CompAngVel.GetClampedToMaxSize(SimulationSpaceSettings.MaxAngularVelocity) + 
			SimulationSpaceSettings.ExternalAngularVelocity;
		SimulationSpaceData.LinearAcceleration = CompLinAcc.GetClampedToMaxSize(SimulationSpaceSettings.MaxLinearAcceleration);
		SimulationSpaceData.AngularAcceleration = CompAngAcc.GetClampedToMaxSize(SimulationSpaceSettings.MaxAngularAcceleration);
		return SimulationSpaceData;
	}

	if (SolverSettings.SimulationSpace == ERigPhysicsSimulationSpace::BoneSpace)
	{
		// World-space component-relative bone velocity and acceleration
		FVector BoneLinVel = 
			(BoneRelComponentTM.GetTranslation() - SimulationSpaceState.BoneRelComponentTM.GetTranslation()) / Dt;
		FVector BoneAngVel = 
			(BoneRelComponentTM.GetRotation() * SimulationSpaceState.BoneRelComponentTM.GetRotation().Inverse()).
			GetShortestArcWith(FQuat::Identity).ToRotationVector() / Dt;
		BoneLinVel = ComponentTM.TransformVector(BoneLinVel);
		BoneAngVel = ComponentTM.TransformVector(BoneAngVel);
		FVector BoneLinAcc = (BoneLinVel - SimulationSpaceState.BoneLinearVelocity) / Dt;
		FVector BoneAngAcc = (BoneAngVel - SimulationSpaceState.BoneAngularVelocity) / Dt;
		SimulationSpaceState.BoneRelComponentTM = BoneRelComponentTM;
		SimulationSpaceState.BoneLinearVelocity = BoneLinVel;
		SimulationSpaceState.BoneAngularVelocity = BoneAngVel;

		// World-space bone velocity and acceleration
		FVector NetAngVel = CompAngVel + BoneAngVel;
		FVector NetAngAcc = CompAngAcc + BoneAngAcc;

		// If we limit the angular velocity, we also need to limit the component of linear velocity
		// that comes from (angvel x offset)
		float AngVelScale = 1.0f;
		float NetAngVelLenSq = static_cast<float>(NetAngVel.SizeSquared());
		if (NetAngVelLenSq > FMath::Square(SimulationSpaceSettings.MaxAngularVelocity))
		{
			AngVelScale = SimulationSpaceSettings.MaxAngularVelocity * FMath::InvSqrt(NetAngVelLenSq);
		}

		// Add the linear velocity and acceleration that comes from rotation of the space about the component
		// NOTE: Component angular velocity contribution is scaled
		FVector SpaceCompOffset = ComponentTM.TransformVector(BoneRelComponentTM.GetTranslation());
		FVector NetLinVel = CompLinVel + BoneLinVel + FVector::CrossProduct(AngVelScale * CompAngVel, SpaceCompOffset);
		FVector NetLinAcc = CompLinAcc + BoneLinAcc + FVector::CrossProduct(AngVelScale * CompAngAcc, SpaceCompOffset);

		NetLinVel *= SimulationSpaceSettings.MovementScale;
		NetLinAcc *= SimulationSpaceSettings.MovementScale;

		SimulationSpaceData.LinearVelocity = 
			NetLinVel.GetClampedToMaxSize(SimulationSpaceSettings.MaxLinearVelocity) + 
			SimulationSpaceSettings.ExternalLinearVelocity;
		SimulationSpaceData.AngularVelocity = 
			NetAngVel.GetClampedToMaxSize(SimulationSpaceSettings.MaxAngularVelocity) + 
			SimulationSpaceSettings.ExternalAngularVelocity;
		SimulationSpaceData.LinearAcceleration = 
			NetLinAcc.GetClampedToMaxSize(SimulationSpaceSettings.MaxLinearAcceleration);
		SimulationSpaceData.AngularAcceleration = 
			NetAngAcc.GetClampedToMaxSize(SimulationSpaceSettings.MaxAngularAcceleration);
		return SimulationSpaceData;
	}

	// Shouldn't get here
	return SimulationSpaceData;
}
