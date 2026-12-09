// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Facades/PVBoneFacade.h"

#include "ProceduralVegetationModule.h"

#include "Facades/PVAttributesNames.h"

#include "Helpers/PVUtilities.h"

#include "Implementations/PVBoneTreeBuilder.h"

#include "Misc/StringBuilder.h"

#include "ProfilingDebugging/CpuProfilerTrace.h"

#include "Utils/PVAttributes.h"

namespace PV::Facades::Internal
{
	static void ReindexBones(TArray<FBoneNode>& OutBones)
	{
		TStringBuilder<32> NameBuilder;

		for (int32 BoneIndex = 0; BoneIndex < OutBones.Num(); ++BoneIndex)
		{
			FBoneNode& Bone = OutBones[BoneIndex];

			ensureMsgf(
				Bone.BoneIndex == BoneIndex
				&& Bone.ParentBoneIndex < BoneIndex
				&& (BoneIndex == 0) == (Bone.ParentBoneIndex == INDEX_NONE),
				TEXT("Bone at position %i is indexed %i and parented to %i, which is not a dense parent-first hierarchy."),
				BoneIndex, Bone.BoneIndex, Bone.ParentBoneIndex);

			if (BoneIndex == 0)
			{
				Bone.BoneName = FName("Root");
				continue;
			}

			NameBuilder.Reset();
			NameBuilder << TEXT("Bone_") << BoneIndex;
			Bone.BoneName = FName(NameBuilder.ToView());
		}
	}
}

namespace PV::Facades
{
	FBoneFacade::FBoneFacade(FManagedArrayCollection& InCollection)
		: BoneName(InCollection, AttributeNames::BoneName, GroupNames::BonesGroup),
		BoneParentIndex(InCollection, AttributeNames::BoneParentIndex, GroupNames::BonesGroup),
		BoneId(InCollection, AttributeNames::BoneId, GroupNames::BonesGroup),
		BonePose(InCollection, AttributeNames::BonePose, GroupNames::BonesGroup),
		BonePointIndex(InCollection, AttributeNames::BonePointIndex, GroupNames::BonesGroup),
		BoneAbsolutePosition(InCollection, AttributeNames::BoneAbsolutePosition, GroupNames::BonesGroup),
		BoneBranchIndex(InCollection, AttributeNames::BoneBranchIndex, GroupNames::BonesGroup)
	{}

	FBoneFacade::FBoneFacade(const FManagedArrayCollection& InCollection)
		: BoneName(InCollection, AttributeNames::BoneName, GroupNames::BonesGroup),
		BoneParentIndex(InCollection, AttributeNames::BoneParentIndex, GroupNames::BonesGroup),
		BoneId(InCollection, AttributeNames::BoneId, GroupNames::BonesGroup),
		BonePose(InCollection, AttributeNames::BonePose, GroupNames::BonesGroup),
		BonePointIndex(InCollection, AttributeNames::BonePointIndex, GroupNames::BonesGroup),
		BoneAbsolutePosition(InCollection, AttributeNames::BoneAbsolutePosition, GroupNames::BonesGroup),
		BoneBranchIndex(InCollection, AttributeNames::BoneBranchIndex, GroupNames::BonesGroup)
	{}

	void FBoneFacade::DefineSchema(FManagedArrayCollection& InCollection)
	{
		InCollection.AddAttribute<int32>(AttributeNames::BoneId, GroupNames::BonesGroup);
		InCollection.AddAttribute<FString>(AttributeNames::BoneName, GroupNames::BonesGroup);
		InCollection.AddAttribute<int32>(AttributeNames::BoneParentIndex, GroupNames::BonesGroup);
		InCollection.AddAttribute<FTransform>(AttributeNames::BonePose, GroupNames::BonesGroup);
		InCollection.AddAttribute<int32>(AttributeNames::BonePointIndex, GroupNames::BonesGroup);
		InCollection.AddAttribute<int32>(AttributeNames::BoneBranchIndex, GroupNames::BonesGroup);
		InCollection.AddAttribute<FVector3f>(AttributeNames::BoneAbsolutePosition, GroupNames::BonesGroup);
		PV::FBoneNjordPixelIdAttribute::AddAttribute(InCollection);
	}

	bool FBoneFacade::IsValid() const
	{
		return BoneId.IsValid();
	}

	const TManagedArray<FString>& FBoneFacade::GetBoneNames() const
	{
		return BoneName.Get();
	}

	const TManagedArray<int32>& FBoneFacade::GetBoneParentIndices() const
	{
		return BoneParentIndex.Get();
	}

	const TManagedArray<FTransform>& FBoneFacade::GetBonePoses() const
	{
		return BonePose.Get();
	}

	bool FBoneFacade::CreateBoneData(TArray<FBoneNode>& OutBones, const float InReductionStrength, const float InMaxBoneArcLength) const
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FBoneFacade::CreateBoneData);

		const FManagedArrayCollection& Collection = BoneId.GetConstCollection();
		if (!Utilities::IsValidGrowthData(Collection))
		{
			UE_LOGF(LogProceduralVegetation, Error, "Cannot create bones, the collection carries no valid growth data to build them from.");
			return false;
		}

		FPVBoneTreeBuilder TreeBuilder(Collection);
		if (!TreeBuilder.IsValid() || !TreeBuilder.Build(InReductionStrength, InMaxBoneArcLength, OutBones))
		{
			return false;
		}

		Internal::ReindexBones(OutBones);

		return true;
	}

	TArray<FBoneNode> FBoneFacade::GetBoneDataFromCollection() const
	{
		TArray<FBoneNode> Bones;
		
		if (!IsValid())
		{
			UE_LOGF(LogProceduralVegetation, Warning, "Trying to get bones with invalid BoneFacade.");
			return Bones;
		}

		const auto NjordPixelIdAttribute = PV::FBoneNjordPixelIdAttribute::FindAttribute(BoneName.GetConstCollection());
		const auto PointNjordPixelIndexAttribute = PV::FPointNjordPixelIndexAttribute::FindAttribute(BoneName.GetConstCollection());

		if (!NjordPixelIdAttribute.IsValid() && !PointNjordPixelIndexAttribute.IsValid())
		{
			UE_LOGF(LogProceduralVegetation, Warning,
				"BoneFacade::GetBoneDataFromCollection() called with no NjordPixelId on the Bones group and no "
				"NjordPixelIndex to fall back on.");
			return Bones;
		}

		Bones.Reserve(BoneName.Num());
		for (int32 BoneIndex = 0; BoneIndex < BoneName.Num(); ++BoneIndex)
		{
			FBoneNode BoneNode;
			BoneNode.BoneName = FName(BoneName[BoneIndex]);
			BoneNode.ParentBoneIndex = BoneParentIndex[BoneIndex];
			BoneNode.PointIndex = BonePointIndex[BoneIndex];
			BoneNode.BranchIndex = BoneBranchIndex[BoneIndex];
			BoneNode.BoneTransform = BonePose[BoneIndex];
			BoneNode.AbsolutePosition = FVector(BoneAbsolutePosition[BoneIndex]);
			BoneNode.BoneIndex = BoneId[BoneIndex];

			if (NjordPixelIdAttribute.IsValidIndex(BoneIndex))
			{
				BoneNode.NjordPixelID = NjordPixelIdAttribute[BoneIndex];
			}
			else
			{
				BoneNode.NjordPixelID = PointNjordPixelIndexAttribute.IsValidIndex(BoneNode.PointIndex)
					? PointNjordPixelIndexAttribute[BoneNode.PointIndex]
					: -1.0f;
			}

			Bones.Add(BoneNode);
		}

		return Bones;
	}

	void FBoneFacade::SetBoneDataToCollection(const TConstArrayView<FBoneNode> InBones)
	{
		if (!IsValid())
		{
			UE_LOGF(LogProceduralVegetation, Warning, "Cannot Set Bones, FBoneFacade is not valid, Schema not defined.");
			return;
		}

		if (BoneName.IsConst())
		{
			UE_LOGF(LogProceduralVegetation, Warning, "Cannot Set Bones, FBoneFacade was built on a const collection.");
			return;
		}

		FManagedArrayCollection& Collection = *BoneName.GetCollection();
		Collection.EmptyGroup(GroupNames::BonesGroup);

		PV::FBoneNjordPixelIdAttributeView NjordPixelIdAttribute = PV::FBoneNjordPixelIdAttribute::AddAttribute(Collection);

		BoneName.Add();
		BoneParentIndex.Add();
		BoneId.Add();
		BonePose.Add();
		BonePointIndex.Add();
		BoneAbsolutePosition.Add();
		BoneBranchIndex.Add();

		const int32 StartIndex = BoneName.AddElements(InBones.Num());
		check(StartIndex == 0);

		TManagedArray<FString>& BoneNames = BoneName.Modify();

		for (int32 BoneIndex = 0; BoneIndex < InBones.Num(); ++BoneIndex)
		{
			const FBoneNode& Bone = InBones[BoneIndex];

			BoneNames[BoneIndex].Reset();
			Bone.BoneName.AppendString(BoneNames[BoneIndex]);

			BoneParentIndex.ModifyAt(BoneIndex, Bone.ParentBoneIndex);
			BonePointIndex.ModifyAt(BoneIndex, Bone.PointIndex);
			BoneBranchIndex.ModifyAt(BoneIndex, Bone.BranchIndex);
			BoneId.ModifyAt(BoneIndex, Bone.BoneIndex);
			BonePose.ModifyAt(BoneIndex, Bone.BoneTransform);
			BoneAbsolutePosition.ModifyAt(BoneIndex, FVector3f(Bone.AbsolutePosition));
			NjordPixelIdAttribute[BoneIndex] = Bone.NjordPixelID;
		}
	}
}
