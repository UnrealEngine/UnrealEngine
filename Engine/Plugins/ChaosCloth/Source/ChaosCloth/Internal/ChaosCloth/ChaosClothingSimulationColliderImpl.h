// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "ChaosCloth/ChaosClothingSimulationCollider.h"
#include "ChaosCloth/ChaosClothComplexColliders.h"
#include "Containers/ArrayView.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Stats/Stats.h"

namespace Chaos
{

template<typename SolverType, typename SimObjectType>
struct TDeformableSimulationCollider<SolverType, SimObjectType>::FLODData
{
	FClothCollisionData ClothCollisionData;
	int32 NumGeometries;  // Number of collision bodies
	TMap<FSolverClothPair, int32> CollisionRangeIds;  // Solver particle range ids

	FLODData() : NumGeometries(0) {}

	void Add(
		SolverType* Solver,
		SimObjectType* Cloth,
		const FClothCollisionData& InClothCollisionData,
		const FClothCollisionDataExtended& InClothCollisionDataExtended,
		const FReal InScale = 1.f,
		const TArray<int32>& UsedBoneIndices = TArray<int32>(),
		const TArray<int32>& UsedSubBoneIndices = TArray<int32>());

	void Remove(SolverType* Solver, SimObjectType* Cloth);

	void Update(SolverType* Solver, SimObjectType* Cloth, const FTransform& ComponentTransform, const TArray<FTransform>& BoneTransforms);

	void Enable(SolverType* Solver, SimObjectType* Cloth, bool bEnable);

	void ResetStartPose(SolverType* Solver, SimObjectType* Cloth);
};

template<typename SolverType, typename SimObjectType>
void TDeformableSimulationCollider<SolverType, SimObjectType>::FLODData::Add(
	SolverType* Solver,
	SimObjectType* Cloth,
	const FClothCollisionData& InClothCollisionData,
	const FClothCollisionDataExtended& InClothCollisionDataExtended,
	const FReal InComponentScale,
	const TArray<int32>& UsedBoneIndices,
	const TArray<int32>& UsedSubBoneIndices)
{
	check(Solver);
	check(Cloth);

	// Keep a list of all collisions
	ClothCollisionData = InClothCollisionData;

	// Apply LocalScaleInv.
	const FReal LocalSpaceScale = Solver->GetLocalSpaceScale();
	check(LocalSpaceScale > UE_SMALL_NUMBER);
	const FReal LocalSpaceScaleInv = 1. / LocalSpaceScale;
	const FReal InScale = InComponentScale * LocalSpaceScaleInv;

	const bool bSupportsComplexColliders = !Solver->IsLegacySolver();
	const FCollisionGeometryCounts Counts = CountCollisionGeometries(ClothCollisionData, InClothCollisionDataExtended, bSupportsComplexColliders);
	NumGeometries = Counts.NumGeometries;

	// Retrieve cloth group Id, or use INDEX_NONE if this collider applies to all cloths (when Cloth == nullptr)
	const uint32 GroupId = Cloth ? Cloth->GetGroupId() : INDEX_NONE;

	// The offset will be set to the first collision particle's index
	// Try to reuse existing offsets when Add is called during the collider update (ie Offset isn't INDEX_NONE)
	int32* const CollisionRangeIdPtr = CollisionRangeIds.Find(FSolverClothPair(Solver, Cloth));
	const bool bIsNewCollider = !CollisionRangeIdPtr;
	int32& CollisionRangeId = bIsNewCollider ? CollisionRangeIds.Add(FSolverClothPair(Solver, Cloth)) : *CollisionRangeIdPtr;
	CollisionRangeId = Solver->AddCollisionParticles(NumGeometries, GroupId, bIsNewCollider ? INDEX_NONE : CollisionRangeId);

	// Must try to add collision particles even when zero, so it will remove any existing collisions
	if (NumGeometries == 0)
	{
		return;
	}

	FClothComplexColliders* const ComplexColliders = bSupportsComplexColliders ? Solver->GetComplexColliders(CollisionRangeId) : nullptr;
	check(!bSupportsComplexColliders || ComplexColliders);

	BuildCollisionGeometries(
		Counts,
		ClothCollisionData,
		InClothCollisionDataExtended,
		InScale,
		UsedBoneIndices,
		UsedSubBoneIndices,
		Solver->GetCollisionBoneIndicesView(CollisionRangeId),
		Solver->GetCollisionBaseTransformsView(CollisionRangeId),
		ComplexColliders,
		[Solver, CollisionRangeId](int32 Index, FImplicitObjectPtr&& Geometry)
		{
			Solver->SetCollisionGeometry(CollisionRangeId, Index, MoveTemp(Geometry));
		});
}

template<typename SolverType, typename SimObjectType>
void TDeformableSimulationCollider<SolverType, SimObjectType>::FLODData::Remove(SolverType* Solver, SimObjectType* Cloth)
{
	CollisionRangeIds.Remove(FSolverClothPair(Solver, Cloth));
}

template<typename SolverType, typename SimObjectType>
void TDeformableSimulationCollider<SolverType, SimObjectType>::FLODData::Update(
	SolverType* Solver,
	SimObjectType* Cloth,
	const FTransform& ComponentTransform,
	const TArray<FTransform>& BoneTransforms)
{
	check(Solver);
	check(Cloth);
	if (NumGeometries)
	{
		const int32 CollisionRangeId = CollisionRangeIds.FindChecked(FSolverClothPair(Solver, Cloth));
		TConstArrayView<int32> BoneIndices = Solver->GetCollisionBoneIndicesView(CollisionRangeId);
		TConstArrayView<Softs::FSolverRigidTransform3> BaseTransforms = Solver->GetCollisionBaseTransformsView(CollisionRangeId);
		TArrayView<Softs::FSolverRigidTransform3> CollisionTransforms = Solver->GetCollisionTransformsView(CollisionRangeId);

		FTransform ComponentToLocalSpaceReal = ComponentTransform;
		ComponentToLocalSpaceReal.AddToTranslation(-Solver->GetLocalSpaceLocation());
		const FReal LocalSpaceScale = Solver->GetLocalSpaceScale();
		check(LocalSpaceScale > UE_SMALL_NUMBER);
		const FReal LocalSpaceScaleInv = 1. / LocalSpaceScale;
		ComponentToLocalSpaceReal.MultiplyScale3D(FVector(LocalSpaceScaleInv));
		ComponentToLocalSpaceReal.ScaleTranslation(LocalSpaceScaleInv);
		const Softs::FSolverTransform3 ComponentToLocalSpace(ComponentToLocalSpaceReal);  // LWC, now in local space, therefore it is safe to use the solver transform type

		// Update the collision transforms
		for (int32 Index = 0; Index < NumGeometries; ++Index)
		{
			const int32 BoneIndex = BoneIndices[Index];
			CollisionTransforms[Index] = BoneTransforms.IsValidIndex(BoneIndex) ?
				BaseTransforms[Index] * Softs::FSolverTransform3(BoneTransforms[BoneIndex]) * ComponentToLocalSpace :  // LWC requires the BoneTransform cast to the solver underlying type
				BaseTransforms[Index] * ComponentToLocalSpace;  // External collisions don't map to a bone
		}

		if (FClothComplexColliders* const ComplexColliders = Solver->GetComplexColliders(CollisionRangeId))
		{
			ComplexColliders->Update(ComponentToLocalSpace, BoneTransforms, CollisionTransforms);
		}
	}
}

template<typename SolverType, typename SimObjectType>
void TDeformableSimulationCollider<SolverType, SimObjectType>::FLODData::Enable(SolverType* Solver, SimObjectType* Cloth, bool bEnable)
{
	check(Solver);
	check(Cloth);
	if (NumGeometries)
	{
		const int32 CollisionRangeId = CollisionRangeIds.FindChecked(FSolverClothPair(Solver, Cloth));
		Solver->EnableCollisionParticles(CollisionRangeId, bEnable);
	}
}

template<typename SolverType, typename SimObjectType>
void TDeformableSimulationCollider<SolverType, SimObjectType>::FLODData::ResetStartPose(SolverType* Solver, SimObjectType* Cloth)
{
	check(Solver);
	check(Cloth);
	if (NumGeometries)
	{
		const int32 CollisionRangeId = CollisionRangeIds.FindChecked(FSolverClothPair(Solver, Cloth));
		Solver->ResetCollisionStartPose(CollisionRangeId, NumGeometries);

		if (FClothComplexColliders* const ComplexColliders = Solver->GetComplexColliders(CollisionRangeId))
		{
			ComplexColliders->ResetStartPose();
		}
	}
}

template<typename SolverType, typename SimObjectType>
TDeformableSimulationCollider<SolverType, SimObjectType>::TDeformableSimulationCollider(const UPhysicsAsset* InPhysicsAsset, const FReferenceSkeleton* InReferenceSkeleton)
	: PhysicsAsset(InPhysicsAsset)
	, ReferenceSkeleton(InReferenceSkeleton)
{
	// Prepare LOD array
	// Note: There aren't any collision LODs stored with this constructor version anymore,
	//       it's only this physics asset's and external collisions.
	const int32 NumLODData = (int32)ECollisionDataType::LODs;
	LODData.Reserve(NumLODData);
	for (int32 Index = 0; Index < NumLODData; ++Index)
	{
		LODData.Add(MakeUnique<FLODData>());
	}
}

template<typename SolverType, typename SimObjectType>
TDeformableSimulationCollider<SolverType, SimObjectType>::~TDeformableSimulationCollider()
{
}

template<typename SolverType, typename SimObjectType>
int32 TDeformableSimulationCollider<SolverType, SimObjectType>::GetNumGeometries() const
{
	int32 NumGeometries = 0;
	for (const TUniquePtr<FLODData>& LODDatum : LODData)
	{
		NumGeometries += LODDatum->NumGeometries;
	}
	return NumGeometries;
}

template<typename SolverType, typename SimObjectType>
FClothCollisionData TDeformableSimulationCollider<SolverType, SimObjectType>::GetCollisionData(const SolverType* Solver, const SimObjectType* Cloth) const
{
	FClothCollisionData ClothCollisionData;
	ClothCollisionData.Append(LODData[(int32)ECollisionDataType::LODless]->ClothCollisionData);
	ClothCollisionData.Append(LODData[(int32)ECollisionDataType::External]->ClothCollisionData);

	const int32 LODIndex = LODIndices.FindChecked(FSolverClothPair(Solver, Cloth));
	if (LODIndex >= (int32)ECollisionDataType::LODs)
	{
		ClothCollisionData.Append(LODData[LODIndex]->ClothCollisionData);
	}
	return ClothCollisionData;
}

template<typename SolverType, typename SimObjectType>
void TDeformableSimulationCollider<SolverType, SimObjectType>::AccumulateCollisionCounts(const SolverType* Solver, FClothCollisionCounts& InOutCounts) const
{
	auto AddCounts = [&InOutCounts](const FClothCollisionData& Data)
	{
		InOutCounts.NumSpheres += Data.Spheres.Num();
		InOutCounts.NumSphereConnections += Data.SphereConnections.Num();
		InOutCounts.NumConvexes += Data.Convexes.Num();
		InOutCounts.NumBoxes += Data.Boxes.Num();
		InOutCounts.NumExtrudedTaperedCapsules += Data.ExtrudedTaperedCapsules.Num();
	};

	// These two slots belong to the collider rather than to any one cloth using it, so they are added
	// once. Adding them per cloth would multiply them by the number of cloths in the simulation.
	AddCounts(LODData[(int32)ECollisionDataType::LODless]->ClothCollisionData);
	AddCounts(LODData[(int32)ECollisionDataType::External]->ClothCollisionData);

	// Walks the collider's own mapping rather than taking a cloth from the caller: only pairs actually
	// registered appear here, and every cloth sharing a collider resolves to the same collider geometry
	// in practice, so the first LOD mapped for this solver stands for all of them.
	for (const TPair<FSolverClothPair, int32>& LODIndex : LODIndices)
	{
		if (LODIndex.Key.Key == Solver && LODIndex.Value >= (int32)ECollisionDataType::LODs)
		{
			AddCounts(LODData[LODIndex.Value]->ClothCollisionData);
			break;
		}
	}
}

template<typename SolverType, typename SimObjectType>
int32 TDeformableSimulationCollider<SolverType, SimObjectType>::GetNumGeometries(int32 InSlotIndex) const
{
	return LODData.IsValidIndex(InSlotIndex) ? LODData[InSlotIndex]->NumGeometries : 0;
}

template<typename SolverType, typename SimObjectType>
int32 TDeformableSimulationCollider<SolverType, SimObjectType>::GetCollisionRangeId(const SolverType* Solver, const SimObjectType* Cloth, int32 InSlotIndex) const
{
	const int32* const CollisionRangeId = LODData.IsValidIndex(InSlotIndex) ? LODData[InSlotIndex]->CollisionRangeIds.Find(FSolverClothPair(Solver, Cloth)) : nullptr;
	return CollisionRangeId ? *CollisionRangeId : INDEX_NONE;
}

template<typename SolverType, typename SimObjectType>
int32 TDeformableSimulationCollider<SolverType, SimObjectType>::GetCollisionRangeId(const SolverType* Solver, const SimObjectType* Cloth, ECollisionDataType CollisionDataType) const
{
	const int32 LODIndex = LODIndices.FindChecked(FSolverClothPair(Solver, Cloth));
	const int32 SlotIndex =
		(CollisionDataType < ECollisionDataType::LODs) ? (int32)CollisionDataType :
		(LODIndex >= (int32)ECollisionDataType::LODs) ? LODIndex : INDEX_NONE;

	return GetCollisionRangeId(Solver, Cloth, SlotIndex);
}

template<typename SolverType, typename SimObjectType>
bool TDeformableSimulationCollider<SolverType, SimObjectType>::GetCollisionRangeIdAndNumGeometries(const SolverType* Solver, const SimObjectType* Cloth, ECollisionDataType CollisionDataType, int32& OutCollisionRangeId, int32& OutNumGeometries) const
{
	OutCollisionRangeId = INDEX_NONE;
	OutNumGeometries = 0;

	const int32 LODIndex = LODIndices.FindChecked(FSolverClothPair(Solver, Cloth));
	const int32 SlotIndex =
		(CollisionDataType < ECollisionDataType::LODs) ? (int32)CollisionDataType :
		(LODIndex >= (int32)ECollisionDataType::LODs) ? LODIndex : INDEX_NONE;

	if (LODData.IsValidIndex(SlotIndex))
	{
		OutCollisionRangeId = LODData[SlotIndex]->CollisionRangeIds.FindChecked(FSolverClothPair(Solver, Cloth));
		OutNumGeometries = LODData[SlotIndex]->NumGeometries;
	}

	return OutCollisionRangeId != INDEX_NONE && OutNumGeometries > 0;
}

template<typename SolverType, typename SimObjectType>
void TDeformableSimulationCollider<SolverType, SimObjectType>::Add(SolverType* Solver, SimObjectType* Cloth)
{
	check(Solver);
	check(Cloth);
	check(Cloth->GetMesh());

	// Can't add a collider twice to the same solver/cloth pair
	check(!LODIndices.Find(FSolverClothPair(Solver, Cloth)));

	// Initialize LODIndex
	int32& LODIndex = LODIndices.Add(FSolverClothPair(Solver, Cloth));
	LODIndex = INDEX_NONE;

	// Initialize scale
	Scale = ComputeColliderScale(Cloth->GetMesh()->GetComponentToWorldTransform(), ReferenceSkeleton, Cloth->GetMesh()->GetDebugName());

	// Create physics asset collisions, this will affect all LODs, so store it at index 0
	FClothCollisionData PhysicsAssetCollisionData;
	FClothCollisionDataExtended PhysicsAssetCollisionDataExtended;
	TArray<int32> UsedBoneIndices;
	TArray<int32> UsedSubBoneIndices;
	ExtractPhysicsAssetCollision(PhysicsAsset, ReferenceSkeleton, PhysicsAssetCollisionData, PhysicsAssetCollisionDataExtended, UsedBoneIndices, UsedSubBoneIndices);

	LODData[(int32)ECollisionDataType::LODless]->Add(Solver, Cloth, PhysicsAssetCollisionData, PhysicsAssetCollisionDataExtended, Scale, UsedBoneIndices, UsedSubBoneIndices);
}

template<typename SolverType, typename SimObjectType>
void TDeformableSimulationCollider<SolverType, SimObjectType>::Remove(SolverType* Solver, SimObjectType* Cloth)
{
	LODIndices.Remove(FSolverClothPair(Solver, Cloth));

	for (TUniquePtr<FLODData>& LODDatum: LODData)
	{
		LODDatum->Remove(Solver, Cloth);
	}
}

template<typename SolverType, typename SimObjectType>
void TDeformableSimulationCollider<SolverType, SimObjectType>::PreUpdate(SolverType* Solver, SimObjectType* Cloth)
{
	check(Solver);
	check(Cloth);

	TRACE_CPUPROFILER_EVENT_SCOPE(DeformableSimulationCollider_PreUpdate);
	SCOPE_CYCLE_COUNTER_STATID(GetColliderUpdateStatId());

	// Add or re-add the external collision particles
	const int32 ExternalCollisionNumGeometries = GetNumGeometries((int32)ECollisionDataType::External);
	const int32 ExternalCollisionCollisionRangeId = GetCollisionRangeId(Solver, Cloth, (int32)ECollisionDataType::External);

	// TODO: Handle external extended data
	// Will need to handle refreshing constraints that hold pointers to data in ComplexColliders

	LODData[(int32)ECollisionDataType::External]->Add(Solver, Cloth, CollisionData ? *CollisionData : FClothCollisionData(), FClothCollisionDataExtended());

	// TODO: Find a better way in case the same number but different collisions are being re-added (hash collision data? Provide user dirty function?)
	bHasExternalCollisionChanged =
		ExternalCollisionNumGeometries != GetNumGeometries((int32)ECollisionDataType::External) ||
		ExternalCollisionCollisionRangeId != GetCollisionRangeId(Solver, Cloth, (int32)ECollisionDataType::External);
}

template<typename SolverType, typename SimObjectType>
void TDeformableSimulationCollider<SolverType, SimObjectType>::Update(SolverType* Solver, SimObjectType* Cloth)
{
	check(Solver);
	check(Cloth);
	check(Cloth->GetMesh());
	TRACE_CPUPROFILER_EVENT_SCOPE(DeformableSimulationCollider_Update);
	SCOPE_CYCLE_COUNTER_STATID(GetColliderUpdateStatId());

	// Update the collision transforms
	// Note: All the LODs are updated at once, so that the previous transforms are always correct during LOD switching
	const FTransform& ComponentTransform = Cloth->GetMesh()->GetComponentToWorldTransform();
	const TArray<FTransform>& BoneTransforms = Cloth->GetMesh()->GetBoneTransforms();
	for (TUniquePtr<FLODData>& LODDatum : LODData)
	{
		LODDatum->Update(Solver, Cloth, ComponentTransform, BoneTransforms);
	}

	// Update current LOD index
	int32& LODIndex = LODIndices.FindChecked(FSolverClothPair(Solver, Cloth));
	const int32 PrevLODIndex = LODIndex;
	LODIndex = (int32)ECollisionDataType::LODs + (Cloth ? Cloth->GetLODIndex(Solver) : INDEX_NONE);
	if (!LODData.IsValidIndex(LODIndex))
	{
		LODIndex = (int32)ECollisionDataType::LODs + INDEX_NONE;
	}

	// Enable particle if the external collisions have changed
	if (bHasExternalCollisionChanged)
	{
		// Enable non LOD collisions at first initialization
		LODData[(int32)ECollisionDataType::External]->Enable(Solver, Cloth, true);

		// Update initial state for collisions
		LODData[(int32)ECollisionDataType::External]->ResetStartPose(Solver, Cloth);
	}

	if (LODIndex != PrevLODIndex)
	{
		if (PrevLODIndex == INDEX_NONE)  // First run
		{
			// Enable non LOD collisions at first initialization
			LODData[(int32)ECollisionDataType::LODless]->Enable(Solver, Cloth, true);

			// Update initial state for collisions
			LODData[(int32)ECollisionDataType::LODless]->ResetStartPose(Solver, Cloth);
		}
		else if (PrevLODIndex >= (int32)ECollisionDataType::LODs)
		{
			// Disable previous LOD
			LODData[PrevLODIndex]->Enable(Solver, Cloth, false);
		}
		if (LODIndex >= (int32)ECollisionDataType::LODs)
		{
			// Enable new LOD
			LODData[LODIndex]->Enable(Solver, Cloth, true);

			if (PrevLODIndex == INDEX_NONE)
			{
				// Update initial state for collisions
				LODData[LODIndex]->ResetStartPose(Solver, Cloth);
			}
		}
	}
}

template<typename SolverType, typename SimObjectType>
void TDeformableSimulationCollider<SolverType, SimObjectType>::ResetStartPose(SolverType* Solver, SimObjectType* Cloth)
{
	for (TUniquePtr<FLODData>& LODDatum : LODData)
	{
		LODDatum->ResetStartPose(Solver, Cloth);
	}
}

template<typename SolverType, typename SimObjectType>
TConstArrayView<Softs::FSolverVec3> TDeformableSimulationCollider<SolverType, SimObjectType>::GetCollisionTranslations(const SolverType* Solver, const SimObjectType* Cloth, ECollisionDataType CollisionDataType) const
{
	check(Solver);
	check(Cloth);

	const int32 CollisionRangeId = GetCollisionRangeId(Solver, Cloth, CollisionDataType);
	return CollisionRangeId != INDEX_NONE ? Solver->GetCollisionParticleXsView(CollisionRangeId) : TConstArrayView<Softs::FSolverVec3>();
}

template<typename SolverType, typename SimObjectType>
TConstArrayView<Softs::FSolverRotation3> TDeformableSimulationCollider<SolverType, SimObjectType>::GetCollisionRotations(const SolverType* Solver, const SimObjectType* Cloth, ECollisionDataType CollisionDataType) const
{
	check(Solver);
	check(Cloth);

	const int32 CollisionRangeId = GetCollisionRangeId(Solver, Cloth, CollisionDataType);
	return CollisionRangeId != INDEX_NONE ? Solver->GetCollisionParticleRsView(CollisionRangeId) : TConstArrayView<Softs::FSolverRotation3>();
}

template<typename SolverType, typename SimObjectType>
TConstArrayView<Softs::FSolverRigidTransform3> TDeformableSimulationCollider<SolverType, SimObjectType>::GetOldCollisionTransforms(const SolverType* Solver, const SimObjectType* Cloth, ECollisionDataType CollisionDataType) const
{
	check(Solver);
	check(Cloth);

	const int32 CollisionRangeId = GetCollisionRangeId(Solver, Cloth, CollisionDataType);
	return CollisionRangeId != INDEX_NONE ? Solver->GetOldCollisionTransformsView(CollisionRangeId) : TConstArrayView<Softs::FSolverRigidTransform3>();
}

template<typename SolverType, typename SimObjectType>
TConstArrayView<FImplicitObjectPtr> TDeformableSimulationCollider<SolverType, SimObjectType>::GetCollisionGeometry(const SolverType* Solver, const SimObjectType* Cloth, ECollisionDataType CollisionDataType) const
{
	check(Solver);
	check(Cloth);

	const int32 CollisionRangeId = GetCollisionRangeId(Solver, Cloth, CollisionDataType);
	return CollisionRangeId != INDEX_NONE ? Solver->GetCollisionGeometryView(CollisionRangeId) : TConstArrayView<FImplicitObjectPtr>();
}

template<typename SolverType, typename SimObjectType>
TConstArrayView<bool> TDeformableSimulationCollider<SolverType, SimObjectType>::GetCollisionStatus(const SolverType* Solver, const SimObjectType* Cloth, ECollisionDataType CollisionDataType) const
{
	check(Solver);
	check(Cloth);

	const int32 CollisionRangeId = GetCollisionRangeId(Solver, Cloth, CollisionDataType);
	return CollisionRangeId != INDEX_NONE ? Solver->GetCollisionStatusView(CollisionRangeId) : TConstArrayView<bool>();
}

}  // End namespace Chaos
