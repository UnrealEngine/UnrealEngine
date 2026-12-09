// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosDeformableBase/DeformableSimulationModelBase.h"

#include "Engine/SkeletalMesh.h"
#include "ReferenceSkeleton.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DeformableSimulationModelBase)

DEFINE_LOG_CATEGORY_STATIC(LogChaosDeformableSimulationModel, Log, All);

namespace UE::Chaos::Deformable::Private
{
	// Memory counter archive for GetResourceSizeEx
	class FMemoryCounterArchive final : public FArchive
	{
	public:
		FMemoryCounterArchive()
			: Size(0)
		{
			SetIsSaving(true);
			SetIsPersistent(true);
			ArIsCountingMemory = true;
		}

		virtual void Serialize(void*, int64 Length) override { Size += Length; }
		virtual int64 TotalSize() override { return Size; }

	private:
		int64 Size;
	};
}

bool FChaosDeformableSimulationLodModel::Serialize(FArchive& Ar)
{
	// Serialize normal tagged property data
	if (Ar.IsLoading() || Ar.IsSaving() || Ar.IsCountingMemory())
	{
		UScriptStruct* const Struct = FChaosDeformableSimulationLodModel::StaticStruct();
		Struct->SerializeTaggedProperties(Ar, (uint8*)this, Struct, nullptr);
	}

	bool bCooked = Ar.IsCooking();
	Ar << bCooked;

#if WITH_EDITORONLY_DATA
	if (bCooked && Ar.IsSaving())
	{
		TArray<FName> WeightMapsToRemove;
		for (TPair<FName, TArray<float>>& WeightMap : WeightMaps)
		{
			if (WeightMap.Key.ToString().StartsWith(TEXT("_")))
			{
				WeightMapsToRemove.Add(WeightMap.Key);
			}
		}
		for (const FName Key : WeightMapsToRemove)
		{
			TArray<float>& Value = WeightMaps.FindChecked(Key);
			Value.Shrink();
			const uint64 Size = (uint64)Value.GetAllocatedSize();
			WeightMaps.Remove(Key);
			UE_LOGF(LogChaosDeformableSimulationModel, Display, "TrimOnCook [%ls]: Removed WeightMap [%ls] (%llu bytes)", *Ar.GetArchiveName(), *Key.ToString(), Size);
		}

		TArray<FName> VertexSetsToRemove;
		for (TPair<FName, TSet<int32>>& VertexSet : VertexSets)
		{
			if (VertexSet.Key.ToString().StartsWith(TEXT("_")))
			{
				VertexSetsToRemove.Add(VertexSet.Key);
			}
		}
		for (const FName Key : VertexSetsToRemove)
		{
			TSet<int32>& Value = VertexSets.FindChecked(Key);
			Value.Shrink();
			const uint64 Size = (uint64)Value.GetAllocatedSize();
			VertexSets.Remove(Key);
			UE_LOGF(LogChaosDeformableSimulationModel, Display, "TrimOnCook [%ls]: Removed VertexSet [%ls] (%llu bytes)", *Ar.GetArchiveName(), *Key.ToString(), Size);
		}

		TArray<FName> FaceSetsToRemove;
		for (TPair<FName, TSet<int32>>& FaceSet : FaceSets)
		{
			if (FaceSet.Key.ToString().StartsWith(TEXT("_")))
			{
				FaceSetsToRemove.Add(FaceSet.Key);
			}
		}
		for (const FName Key : FaceSetsToRemove)
		{
			TSet<int32>& Value = FaceSets.FindChecked(Key);
			Value.Shrink();
			const uint64 Size = (uint64)Value.GetAllocatedSize();
			FaceSets.Remove(Key);
			UE_LOGF(LogChaosDeformableSimulationModel, Display, "TrimOnCook [%ls]: Removed FaceSet [%ls] (%llu bytes)", *Ar.GetArchiveName(), *Key.ToString(), Size);
		}
	}
#endif

	// Serialize weight maps (not a tagged property)
	Ar << WeightMaps;

	Ar << LODTransitionUpData;
	Ar << LODTransitionDownData;

	Ar << VertexSets;
	Ar << FaceIntMaps;
	Ar << FaceSets;

	// Return true to confirm that serialization has already been taken care of
	return true;
}

void FChaosDeformableSimulationLodModel::GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize)
{
	UE::Chaos::Deformable::Private::FMemoryCounterArchive Ar;
	Serialize(Ar);
	CumulativeResourceSize.AddDedicatedSystemMemoryBytes(Ar.TotalSize());
}

int32 FChaosDeformableSimulationLodModel::CalcMaxBoneInfluences() const
{
	int32 MaxBoneInfluences = 0;
	for (const FClothVertBoneData& ClothVertBoneData : BoneData)
	{
		MaxBoneInfluences = FMath::Max(MaxBoneInfluences, ClothVertBoneData.NumInfluences);
	}
	return MaxBoneInfluences;
}

TArray<TConstArrayView<TTuple<int32, int32, float>>> FChaosDeformableSimulationModelBase::GetTethers(int32 LodIndex) const
{
	TArray<TConstArrayView<TTuple<int32, int32, float>>> Tethers;
	if (IsValidLodIndex(LodIndex))
	{
		const FClothTetherData& ClothTetherData = DeformableSimulationLodModels[LodIndex].TetherData;

		const int32 NumTetherBatches = ClothTetherData.Tethers.Num();
		Tethers.Reserve(NumTetherBatches);
		for (int32 Index = 0; Index < NumTetherBatches; ++Index)
		{
			Tethers.Emplace(TConstArrayView<TTuple<int32, int32, float>>(ClothTetherData.Tethers[Index]));
		}
	}
	return Tethers;
}

void FChaosDeformableSimulationModelBase::GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize)
{
	UE::Chaos::Deformable::Private::FMemoryCounterArchive Ar;

	UScriptStruct* const Struct = TypedScriptStruct();
	Struct->SerializeTaggedProperties(Ar, (uint8*)this, Struct, nullptr);

	CumulativeResourceSize.AddDedicatedSystemMemoryBytes(Ar.TotalSize());
}

void FChaosDeformableSimulationModelBase::RemapBoneIndices(const TArray<int32>& BoneMap)
{
	// Default to the root bone index whenever an invalid index is provided to avoid any issues further on
	constexpr int32 RootBoneIndex = 0;

	// Remap the reference bone if needed
	ReferenceBoneIndex = BoneMap.IsValidIndex(ReferenceBoneIndex) ? BoneMap[ReferenceBoneIndex] : RootBoneIndex;

	// An unset or unmapped rotation reference bone falls back to the reference bone rather than the root
	RotationReferenceBoneIndex = BoneMap.IsValidIndex(RotationReferenceBoneIndex) ? BoneMap[RotationReferenceBoneIndex] : INDEX_NONE;

	// UsedBoneIndices is used to reindex from the subset index to the actual skeleton bone index, so needs updating
	for (int32& UsedBoneIndex : UsedBoneIndices)
	{
		UsedBoneIndex = BoneMap.IsValidIndex(UsedBoneIndex) ? BoneMap[UsedBoneIndex] : RootBoneIndex;
	}
}

bool FChaosDeformableSimulationModelBase::BuildBoneRemapTables(const USkeletalMesh& SkeletalMesh, FChaosDeformableBoneRemapTables& OutTables) const
{
	const int32 NumUsedBones = UsedBoneNames.Num();

	OutTables.RemappedUsedBoneIndices.SetNumUninitialized(NumUsedBones);

	bool bNeedsBoneRemap = false;

	// Construct the bone remap using the provided SkeletalMesh and check if we actually need the remap.
	for (int32 UsedBoneNameIndex = 0; UsedBoneNameIndex < NumUsedBones; ++UsedBoneNameIndex)
	{
		const FName& BoneName = UsedBoneNames[UsedBoneNameIndex];
		const int32 RefSkeletonBoneIndex = SkeletalMesh.GetRefSkeleton().FindBoneIndex(BoneName);

		bNeedsBoneRemap |= UsedBoneIndices[UsedBoneNameIndex] != RefSkeletonBoneIndex;

		OutTables.RemappedUsedBoneIndices[UsedBoneNameIndex] = FMath::Max(0, RefSkeletonBoneIndex);  // If not found, map to the root.
	}

	const int32 NumLodModels = DeformableSimulationLodModels.Num();
	OutTables.PerLodRequiredExtraBoneIndices.SetNum(NumLodModels);

	// Recreate RequiredExtraBoneIndices for each LOD model.
	for (int32 LodIndex = 0; LodIndex < NumLodModels; ++LodIndex)
	{
		OutTables.PerLodRequiredExtraBoneIndices[LodIndex].Reserve(DeformableSimulationLodModels[LodIndex].RequiredExtraBoneIndices.Num());

		for (const uint16 BoneIndex : DeformableSimulationLodModels[LodIndex].RequiredExtraBoneIndices)
		{
			const int32 BoneNameIndex = UsedBoneIndices.Find((int32)BoneIndex);
			if (BoneNameIndex != INDEX_NONE)
			{
				const FName& BoneName = UsedBoneNames[BoneNameIndex];
				const int32 RefSkeletonBoneNameIndex = SkeletalMesh.GetRefSkeleton().FindBoneIndex(BoneName);

				// NOTE: This removes the bone from the required if not found.
				if (RefSkeletonBoneNameIndex != INDEX_NONE)
				{
					OutTables.PerLodRequiredExtraBoneIndices[LodIndex].Add((uint16)RefSkeletonBoneNameIndex);
				}
			}
		}

		bNeedsBoneRemap |= OutTables.PerLodRequiredExtraBoneIndices[LodIndex] != DeformableSimulationLodModels[LodIndex].RequiredExtraBoneIndices;
	}

	// If no remap is needed, the caller can skip the creation of the transient simulation model.
	if (!bNeedsBoneRemap)
	{
		return false;
	}

	// Remap the reference bone by name, falling back to the root when not found to prevent issues downstream.
	OutTables.RemappedReferenceBoneIndex = 0;
	const int32 ReferenceBoneNameIndex = UsedBoneIndices.Find(ReferenceBoneIndex);
	if (ReferenceBoneNameIndex != INDEX_NONE)
	{
		const FName& ReferenceBoneName = UsedBoneNames[ReferenceBoneNameIndex];
		const int32 RefSkeletonBoneIndex = SkeletalMesh.GetRefSkeleton().FindBoneIndex(ReferenceBoneName);
		if (RefSkeletonBoneIndex != INDEX_NONE)
		{
			OutTables.RemappedReferenceBoneIndex = RefSkeletonBoneIndex;
		}
	}

	// A rotation reference bone missing from the target skeleton falls back to the reference bone rather than the root
	OutTables.RemappedRotationReferenceBoneIndex = INDEX_NONE;
	const int32 RotationReferenceBoneNameIndex = UsedBoneIndices.Find(RotationReferenceBoneIndex);
	if (RotationReferenceBoneNameIndex != INDEX_NONE)
	{
		OutTables.RemappedRotationReferenceBoneIndex = SkeletalMesh.GetRefSkeleton().FindBoneIndex(UsedBoneNames[RotationReferenceBoneNameIndex]);
	}

	return true;
}

void FChaosDeformableSimulationModelBase::ApplyBoneRemapTables(FChaosDeformableBoneRemapTables&& Tables)
{
	check(Tables.PerLodRequiredExtraBoneIndices.Num() == DeformableSimulationLodModels.Num());

	ReferenceBoneIndex = Tables.RemappedReferenceBoneIndex;
	RotationReferenceBoneIndex = Tables.RemappedRotationReferenceBoneIndex;
	UsedBoneIndices = MoveTemp(Tables.RemappedUsedBoneIndices);

	for (int32 LodIndex = 0; LodIndex < DeformableSimulationLodModels.Num(); ++LodIndex)
	{
		DeformableSimulationLodModels[LodIndex].RequiredExtraBoneIndices = MoveTemp(Tables.PerLodRequiredExtraBoneIndices[LodIndex]);
	}
}
