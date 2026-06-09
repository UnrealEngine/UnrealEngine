// Copyright Epic Games, Inc. All Rights Reserved.

#include "BoneControllers/RigidBodyNodeShared.h"
#include "BoneControllers/AnimNode_RigidBody.h"

#include "Animation/AnimInstance.h"
#include "Chaos/Real.h"
#include "Chaos/Rotation.h"
#include "Chaos/Vector.h"
#include "Engine/SkeletalMesh.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "Physics/ImmediatePhysics/ImmediatePhysicsActorHandle.h"
#include "Physics/ImmediatePhysics/ImmediatePhysicsSimulation.h"

namespace UE::Anim::RigidBody
{

//======================================================================================================================
void InitSimulationSpace(
	FSimSpaceMotionState& MotionState,
	const ESimulationSpace SimulationSpace,
	const FTransform&      ComponentToWorld,
	const FTransform&      BoneToComponent)
{
	const FTransform SimulationSpaceTransform =
		SpaceToWorldTransform(SimulationSpace, ComponentToWorld, BoneToComponent);
	MotionState.PreviousSimulationSpaceTransform = SimulationSpaceTransform;
	MotionState.PreviousPreviousSimulationSpaceTransform = SimulationSpaceTransform;
	MotionState.PreviousDt = 1.0f / 30.0f;
}

//======================================================================================================================
void CalculateSimulationSpaceMotion(
	FSimSpaceMotionState&    MotionState,
	const ESimulationSpace   Space,
	const FTransform&        SimulationSpaceTransform,
	const float              Dt,
	const FSimSpaceSettings& Settings,
	FVector&                 SpaceLinearVel,
	FVector&                 SpaceAngularVel,
	FVector&                 SpaceLinearAcc,
	FVector&                 SpaceAngularAcc)
{
	SpaceLinearVel = FVector::ZeroVector;
	SpaceAngularVel = FVector::ZeroVector;
	SpaceLinearAcc = FVector::ZeroVector;
	SpaceAngularAcc = FVector::ZeroVector;

	// If the system is disabled, nothing else to do
	if ((Settings.WorldAlpha == 0.0f) || (Dt < UE_SMALL_NUMBER))
	{
		return;
	}

	// If the simulation is in world space, the simulation space is stationary
	if (Space == ESimulationSpace::WorldSpace)
	{
		SpaceLinearVel = Settings.ExternalLinearVelocity;
		SpaceAngularVel = Settings.ExternalAngularVelocity;
		return;
	}

	// World-space component linear velocity and acceleration
	FVector PrevSpaceLinearVel = Chaos::FVec3::CalculateVelocity(
		MotionState.PreviousPreviousSimulationSpaceTransform.GetTranslation(), 
		MotionState.PreviousSimulationSpaceTransform.GetTranslation(), 
		MotionState.PreviousDt);
	SpaceLinearVel = Chaos::FVec3::CalculateVelocity(MotionState.PreviousSimulationSpaceTransform.GetTranslation(), SimulationSpaceTransform.GetTranslation(), Dt);
	SpaceLinearAcc = (SpaceLinearVel - PrevSpaceLinearVel) / Dt;

	// World-space component angular velocity and acceleration
	FVector PrevSpaceAngularVel = Chaos::FRotation3::CalculateAngularVelocity(
		MotionState.PreviousPreviousSimulationSpaceTransform.GetRotation(), 
		MotionState.PreviousSimulationSpaceTransform.GetRotation(), 
		MotionState.PreviousDt);
	SpaceAngularVel = Chaos::FRotation3::CalculateAngularVelocity(
		MotionState.PreviousSimulationSpaceTransform.GetRotation(), SimulationSpaceTransform.GetRotation(), Dt);
	SpaceAngularAcc = (SpaceAngularVel - PrevSpaceAngularVel) / Dt;

	// Apply Z scale
	SpaceLinearVel.Z *= Settings.VelocityScaleZ;
	SpaceLinearAcc.Z *= Settings.VelocityScaleZ;

	// Clamped world-space motion of the simulation space
	SpaceLinearVel = SpaceLinearVel.GetClampedToMaxSize(Settings.MaxLinearVelocity) + Settings.ExternalLinearVelocity;
	SpaceAngularVel = SpaceAngularVel.GetClampedToMaxSize(Settings.MaxAngularVelocity) + Settings.ExternalAngularVelocity;
	SpaceLinearAcc = SpaceLinearAcc.GetClampedToMaxSize(Settings.MaxLinearAcceleration);
	SpaceAngularAcc = SpaceAngularAcc.GetClampedToMaxSize(Settings.MaxAngularAcceleration);

	// Transform world-space motion into simulation space
	SpaceLinearVel = SimulationSpaceTransform.InverseTransformVector(SpaceLinearVel);
	SpaceAngularVel = SimulationSpaceTransform.InverseTransformVectorNoScale(SpaceAngularVel);
	SpaceLinearAcc = SimulationSpaceTransform.InverseTransformVector(SpaceLinearAcc);
	SpaceAngularAcc = SimulationSpaceTransform.InverseTransformVectorNoScale(SpaceAngularAcc);

	// Apply WorldAlpha to simulation space motion (usually to reduce it)
	SpaceLinearVel *= Settings.WorldAlpha;
	SpaceLinearAcc *= Settings.WorldAlpha;
	SpaceAngularVel *= Settings.WorldAlpha;
	SpaceAngularAcc *= Settings.WorldAlpha;

	MotionState.PreviousPreviousSimulationSpaceTransform = MotionState.PreviousSimulationSpaceTransform;
	MotionState.PreviousSimulationSpaceTransform = SimulationSpaceTransform;
	MotionState.PreviousDt = Dt;
}

//======================================================================================================================
void FillBodyVelocityFromPose(
	FBodyAnimData&    BodyData,
	const FTransform& PrevSimSpaceTM,
	const FTransform& NextSimSpaceTM,
	const float       DeltaSeconds)
{
	if (DeltaSeconds > UE_SMALL_NUMBER)
	{
		// Linear velocity
		BodyData.TransferedBoneLinearVelocity =
			(NextSimSpaceTM.GetLocation() - PrevSimSpaceTM.GetLocation()) / DeltaSeconds;

		// Angular velocity - use the shortest-arc rotation vector so the magnitude does not wrap
		// when the per-frame rotation exceeds pi.
		const FQuat DeltaRotation =
			(NextSimSpaceTM.GetRotation().Inverse() * PrevSimSpaceTM.GetRotation()).GetShortestArcWith(FQuat::Identity);
		BodyData.TransferedBoneAngularVelocity = DeltaRotation.ToRotationVector() / DeltaSeconds;
	}
	else
	{
		BodyData.TransferedBoneLinearVelocity = FVector::ZeroVector;
		BodyData.TransferedBoneAngularVelocity = FVector::ZeroVector;
	}
}

//======================================================================================================================
void ComputeBodyInsertionOrder(TArray<FBoneIndexType>& InsertionOrder, const USkeletalMeshComponent& SKC)
{
	// We want to ensure simulated bodies are sorted by LOD so that the first simulated bodies are
	// at the highest LOD. Since LOD2 is a subset of LOD1 which is a subset of LOD0 we can change
	// the number of simulated bodies without any reordering For this to work we must first insert
	// all simulated bodies in the right order. We then insert all the kinematic bodies in the right order

	InsertionOrder.Reset();

	if (SKC.GetSkeletalMeshAsset() == nullptr)
	{
		return;
	}

	const int32 NumLODs = SKC.GetNumLODs();
	if(NumLODs > 0)
	{
		TArray<FBoneIndexType> RequiredBones0;
		TArray<FBoneIndexType> ComponentSpaceTMs0;
		SKC.ComputeRequiredBones(RequiredBones0, ComponentSpaceTMs0, 0, /*bIgnorePhysicsAsset=*/ true);

		TArray<bool> InSortedOrder;
		InSortedOrder.AddZeroed(SKC.GetSkeletalMeshAsset()->GetRefSkeleton().GetNum());

		auto MergeIndices = [&InsertionOrder, &InSortedOrder](const TArray<FBoneIndexType>& RequiredBones) -> void
		{
			for (FBoneIndexType BoneIdx : RequiredBones)
			{
				if (!InSortedOrder[BoneIdx])
				{
					InsertionOrder.Add(BoneIdx);
				}

				InSortedOrder[BoneIdx] = true;
			}
		};


		for(int32 LodIdx = NumLODs - 1; LodIdx > 0; --LodIdx)
		{
			TArray<FBoneIndexType> RequiredBones;
			TArray<FBoneIndexType> ComponentSpaceTMs;
			SKC.ComputeRequiredBones(RequiredBones, ComponentSpaceTMs, LodIdx, /*bIgnorePhysicsAsset=*/ true);
			MergeIndices(RequiredBones);
		}

		MergeIndices(RequiredBones0);
	}
}

//======================================================================================================================
UPhysicsAsset* GetPhysicsAssetToBeUsed(
	const UAnimInstance* InAnimInstance,
	UPhysicsAsset*       OverridePhysicsAsset,
	bool                 bDefaultToSkeletalMeshPhysicsAsset)
{
	if (IsValid(OverridePhysicsAsset))
	{
		return OverridePhysicsAsset;
	}

	if (InAnimInstance)
	{
		const USkeletalMeshComponent* SkeletalMeshComp = InAnimInstance->GetSkelMeshComponent();
		if (bDefaultToSkeletalMeshPhysicsAsset && SkeletalMeshComp)
		{
			return SkeletalMeshComp->GetPhysicsAsset();
		}
	}

	return nullptr;
}

//======================================================================================================================
int32 GetLODThreshold(int32 LocalLODThreshold, int32 CVarLODThresholdValue, bool bUseLocalLODThresholdOnly)
{
	if (bUseLocalLODThresholdOnly || CVarLODThresholdValue == -1)
	{
		return LocalLODThreshold;
	}
	else
	{
		if (LocalLODThreshold != -1)
		{
			return FMath::Min(LocalLODThreshold, CVarLODThresholdValue);
		}
		else
		{
			return CVarLODThresholdValue;
		}
	}
}

//======================================================================================================================
void AddImpulseAtLocation(
	TArrayView<ImmediatePhysics::FActorHandle*> Bodies,
	const FVector& Impulse,
	const FVector& Location,
	const FName    BoneName)
{
	// Find the body. This is currently only used in the editor and will need optimizing if used in game
	for (ImmediatePhysics::FActorHandle* Body : Bodies)
	{
		if (Body->GetName() == BoneName)
		{
			Body->AddImpulseAtLocation(Impulse, Location);
		}
	}
}

//======================================================================================================================
void RemoveClothColliderObjects(
	ImmediatePhysics::FSimulation* Simulation,
	TArray<FClothCollider>&        ClothColliders)
{
	for (const FClothCollider& ClothCollider : ClothColliders)
	{
		Simulation->DestroyActor(ClothCollider.ActorHandle);
	}

	ClothColliders.Reset();
}

//======================================================================================================================
void ExpireWorldObjects(
	TMap<const UPrimitiveComponent*, FWorldObject>& ComponentsInSim,
	int32                                           ComponentsInSimTick,
	int32                                           ExpireTickCount,
	TFunctionRef<bool(const UPrimitiveComponent*)>  IsStillDesired)
{
	// Invalidate deleted and expired world objects
	for (auto& WorldEntry : ComponentsInSim)
	{
		FWorldObject& WorldObject = WorldEntry.Value;
		const UPrimitiveComponent* WorldComp = WorldObject.Component.Get();

		// Do we need to expire this object?
		const bool bIsInvalid =
			((ComponentsInSimTick - WorldObject.LastSeenTick) > ExpireTickCount) // Haven't seen this object for a while
			|| !IsStillDesired(WorldComp);

		// Remove from sim if necessary
		if (bIsInvalid)
		{
			WorldObject.bExpired = true;
		}
	}
}

//======================================================================================================================
void PurgeExpiredWorldObjects(
	ImmediatePhysics::FSimulation*                  Simulation,
	TMap<const UPrimitiveComponent*, FWorldObject>& ComponentsInSim)
{
	// Destroy expired simulated objects
	TArray<const UPrimitiveComponent*> PurgedEntries;
	for (auto& WorldEntry : ComponentsInSim)
	{
		FWorldObject& WorldObject = WorldEntry.Value;

		if (WorldObject.bExpired)
		{
			Simulation->DestroyActor(WorldObject.ActorHandle);
			WorldObject.ActorHandle = nullptr;

			PurgedEntries.Add(WorldEntry.Key);
		}
	}

	// Remove purged map entries
	for (const UPrimitiveComponent* PurgedEntry : PurgedEntries)
	{
		ComponentsInSim.Remove(PurgedEntry);
	}
}

} // namespace UE::Anim::RigidBody
