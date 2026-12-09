// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Implementations/PVBoneBuilder.h"

#include <atomic>

#include "ProceduralVegetationModule.h"
#include "SkeletalMeshAttributes.h"

#include "Algo/BinarySearch.h"

#include "Async/ParallelFor.h"

#include "DataTypes/PVLODData.h"
#include "DataTypes/PVMeshData.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/DynamicVertexSkinWeightsAttribute.h"

#include "Facades/PVBoneFacade.h"

#include "GeometryCollection/GeometryCollection.h"
#include "GeometryCollection/TransformCollection.h"

#include "Helpers/PVAttributesHelper.h"

#include "ProfilingDebugging/CpuProfilerTrace.h"

#include "Utils/PVAttributes.h"
#include "Utils/PVDynamicMeshVertexAttribute.h"

namespace PV::BoneBuilder::Internal
{
	// Largest number of bones one vertex may blend across.
	constexpr int32 MaxBoneCount = 2;

	// Sharpens the falloff between neighbouring bones.
	constexpr float DefaultBlendStiffness = 0.2f;

	// Largest number of duplicate bud numbers listed in the log.
	constexpr int32 MaxLoggedDuplicateBudNumbers = 8;

	// Weights are scaled by their max to stay inside FBoneWeight's [0, 1] range, then re-normalized to sum to 1.
	static UE::AnimationCore::FBoneWeights MakeWeights(
		const TConstArrayView<TPair<FBoneIndexType, float>> InRaw,
		const UE::AnimationCore::FBoneWeightsSettings& InSettings
	)
	{
		using namespace UE::AnimationCore;

		float MaxWeight = 0.0f;
		for (const TPair<FBoneIndexType, float>& Entry : InRaw)
		{
			MaxWeight = FMath::Max(MaxWeight, Entry.Value);
		}
		if (MaxWeight <= 0.0f)
		{
			return {};
		}

		TArray<FBoneWeight, TInlineAllocator<MaxInlineBoneWeightCount>> BoneWeights;
		for (const TPair<FBoneIndexType, float>& Entry : InRaw)
		{
			if (Entry.Value > 0.0f)
			{
				BoneWeights.Add(FBoneWeight(Entry.Key, Entry.Value / MaxWeight));
			}
		}
		return FBoneWeights::Create(BoneWeights, InSettings);
	}

	class FBoneSkeletonLayout
	{
	public:
		FBoneSkeletonLayout(const FManagedArrayCollection& InBoneSkeleton, TConstArrayView<Facades::FBoneNode> InBones);

		bool IsValid() const
		{
			return bIsValid;
		}

		int32 NumBranches() const
		{
			return BonesPerBranch.Num();
		}

		UE::AnimationCore::FBoneWeights ComputeWeightsForBranchPoint(int32 InBranchIndex, float InPointLengthFromRoot, float InBlendStiffness) const;

	private:
		TConstArrayView<Facades::FBoneNode> Bones;
		FPointLengthFromRootAttributeConstView PointLengthFromRoot;
		TArray<TArray<int32>> BonesPerBranch;
		TArray<TArray<float>> AnchorPerBranch;
		UE::AnimationCore::FBoneWeightsSettings WeightsSettings;
		int32 FallbackBoneIndex = INDEX_NONE;
		bool bIsValid = false;
	};

	FBoneSkeletonLayout::FBoneSkeletonLayout(const FManagedArrayCollection& InBoneSkeleton, const TConstArrayView<Facades::FBoneNode> InBones)
		: Bones(InBones)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(PV::BoneBuilder::FBoneSkeletonLayout);

		using namespace UE::AnimationCore;

		const FBranchPointsAttributeConstView BoneBranchPoints = FBranchPointsAttribute::FindAttribute(InBoneSkeleton);
		PointLengthFromRoot = FPointLengthFromRootAttribute::FindAttribute(InBoneSkeleton);

		if (!ValidateAttributeCollection(BoneBranchPoints, PointLengthFromRoot))
		{
			UE_LOGF(LogProceduralVegetation, Error,
				"Cannot compute skin weights, the bone skeleton is missing its branch points or length from root.");
			return;
		}

		WeightsSettings.SetNormalizeType(EBoneWeightNormalizeType::Always);
		WeightsSettings.SetMaxWeightCount(MaxBoneCount);

		const int32 NumBoneBranches = BoneBranchPoints.Num();

		BonesPerBranch.SetNum(NumBoneBranches);
		for (int32 BoneIndex = 0; BoneIndex < Bones.Num(); ++BoneIndex)
		{
			const Facades::FBoneNode& Bone = Bones[BoneIndex];
			if (PointLengthFromRoot.IsValidIndex(Bone.PointIndex) && BonesPerBranch.IsValidIndex(Bone.BranchIndex))
			{
				BonesPerBranch[Bone.BranchIndex].Add(BoneIndex);
			}
		}
		for (TArray<int32>& BranchBones : BonesPerBranch)
		{
			BranchBones.Sort([this](const int32 A, const int32 B)
				{
					return PointLengthFromRoot[Bones[A].PointIndex] < PointLengthFromRoot[Bones[B].PointIndex];
				});
		}

		AnchorPerBranch.SetNum(NumBoneBranches);
		for (int32 BranchIndex = 0; BranchIndex < NumBoneBranches; ++BranchIndex)
		{
			const TArray<int32>& BranchBones = BonesPerBranch[BranchIndex];
			TArray<float>& Anchors = AnchorPerBranch[BranchIndex];
			Anchors.SetNumUninitialized(BranchBones.Num());
			if (BranchBones.IsEmpty())
			{
				continue;
			}

			const TArray<int32>& BranchPoints = BoneBranchPoints[BranchIndex];
			const int32 TipPointIndex = BranchPoints.IsEmpty() ? INDEX_NONE : BranchPoints.Last();
			const float TipLengthFromRoot = PointLengthFromRoot.IsValidIndex(TipPointIndex) ? PointLengthFromRoot[TipPointIndex] : 0.0f;
			for (int32 i = 0; i < BranchBones.Num(); ++i)
			{
				const float SegmentStart = PointLengthFromRoot[Bones[BranchBones[i]].PointIndex];
				const float SegmentEnd = (i + 1 < BranchBones.Num())
					? PointLengthFromRoot[Bones[BranchBones[i + 1]].PointIndex]
					: FMath::Max(TipLengthFromRoot, SegmentStart);
				Anchors[i] = 0.5f * (SegmentStart + SegmentEnd);
			}
		}

		FallbackBoneIndex = Bones.IsEmpty() ? INDEX_NONE : Bones[0].BoneIndex;

		bIsValid = true;
	}

	UE::AnimationCore::FBoneWeights FBoneSkeletonLayout::ComputeWeightsForBranchPoint(
		const int32 InBranchIndex,
		const float InPointLengthFromRoot,
		const float InBlendStiffness
	) const
	{
		TArray<TPair<FBoneIndexType, float>, TInlineAllocator<MaxBoneCount + 1>> Influences;

		if (!BonesPerBranch.IsValidIndex(InBranchIndex) || BonesPerBranch[InBranchIndex].IsEmpty())
		{
			if (FallbackBoneIndex != INDEX_NONE)
			{
				Influences.Emplace(static_cast<FBoneIndexType>(FallbackBoneIndex), 1.0f);
			}
			return MakeWeights(Influences, WeightsSettings);
		}

		const TArray<int32>& BranchBones = BonesPerBranch[InBranchIndex];
		const TArray<float>& Anchors = AnchorPerBranch[InBranchIndex];

		const int32 Upper = Algo::LowerBound(Anchors, InPointLengthFromRoot);

		if (Upper == 0 || Upper == Anchors.Num())
		{
			const int32 NearestBone = Upper == 0 ? BranchBones[0] : BranchBones.Last();
			Influences.Emplace(static_cast<FBoneIndexType>(Bones[NearestBone].BoneIndex), 1.0f);
		}
		else
		{
			const int32 EndIndex = FMath::Max(0, Upper - MaxBoneCount + 1);
			for (int32 i = Upper; i >= EndIndex; --i)
			{
				const int32 BoneIndex = BranchBones[i];

				const float StartAnchor = PointLengthFromRoot[Bones[BoneIndex].PointIndex];
				const float EndAnchor = Anchors[i];
				const float SegmentLength = FMath::Max((EndAnchor - StartAnchor) * 2.0f, UE_KINDA_SMALL_NUMBER);

				const float Distance = FMath::Max(FMath::Abs(InPointLengthFromRoot - Anchors[i]) / SegmentLength, UE_KINDA_SMALL_NUMBER);
				const float StiffenedWeight = FMath::Square(1.0f / FMath::Lerp(Distance, Distance * Distance, InBlendStiffness));
				Influences.Emplace(static_cast<FBoneIndexType>(Bones[BoneIndex].BoneIndex), StiffenedWeight);
			}
		}

		return MakeWeights(Influences, WeightsSettings);
	}

	class FBranchPointSkinWeights
	{
	public:
		FBranchPointSkinWeights(const FBoneSkeletonLayout& InLayout, const FManagedArrayCollection& InVertexSkeleton, float InBlendStiffness);

		bool IsValid() const
		{
			return bIsValid;
		}

		const UE::AnimationCore::FBoneWeights* Find(int32 InBranchIndex, int32 InBranchPointIndex) const
		{
			if (WeightsPerBranchPoint.IsValidIndex(InBranchIndex) && WeightsPerBranchPoint[InBranchIndex].IsValidIndex(InBranchPointIndex))
			{
				return &WeightsPerBranchPoint[InBranchIndex][InBranchPointIndex];
			}
			return nullptr;
		}

	private:
		TArray<TArray<UE::AnimationCore::FBoneWeights>> WeightsPerBranchPoint;
		bool bIsValid = false;
	};

	FBranchPointSkinWeights::FBranchPointSkinWeights(
		const FBoneSkeletonLayout& InLayout,
		const FManagedArrayCollection& InVertexSkeleton,
		const float InBlendStiffness
	)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(PV::BoneBuilder::FBranchPointSkinWeights);

		using namespace UE::AnimationCore;

		if (!InLayout.IsValid())
		{
			return;
		}

		const FBranchPointsAttributeConstView VertexBranchPoints = FBranchPointsAttribute::FindAttribute(InVertexSkeleton);
		const FPointLengthFromRootAttributeConstView VertexPointLengthFromRoot = FPointLengthFromRootAttribute::FindAttribute(InVertexSkeleton);

		if (!ValidateAttributeCollection(VertexBranchPoints, VertexPointLengthFromRoot))
		{
			UE_LOGF(LogProceduralVegetation, Error,
				"Cannot compute skin weights, the meshed skeleton is missing its branch points or length from root.");
			return;
		}

		if (!ensureMsgf(InLayout.NumBranches() == VertexBranchPoints.Num(),
			TEXT("Bone skeleton has %d branches but the meshed skeleton has %d; bone indices are only meaningful within one tier."),
			InLayout.NumBranches(), VertexBranchPoints.Num()))
		{
			return;
		}

		const int32 NumBranches = VertexBranchPoints.Num();

		WeightsPerBranchPoint.SetNum(NumBranches);
		ParallelFor(
			NumBranches,
			[this, &InLayout, VertexBranchPoints, VertexPointLengthFromRoot, InBlendStiffness](const int32 BranchIndex)
				{
					const TArray<int32>& BranchPoints = VertexBranchPoints[BranchIndex];
					TArray<FBoneWeights>& BranchWeights = WeightsPerBranchPoint[BranchIndex];
					BranchWeights.SetNum(BranchPoints.Num());
					for (int32 LocalPointIndex = 0; LocalPointIndex < BranchPoints.Num(); ++LocalPointIndex)
					{
						const int32 PointIndex = BranchPoints[LocalPointIndex];
						const float PointLengthFromRoot = VertexPointLengthFromRoot.IsValidIndex(PointIndex)
							? VertexPointLengthFromRoot[PointIndex]
							: 0.0f;
						BranchWeights[LocalPointIndex] = InLayout.ComputeWeightsForBranchPoint(BranchIndex, PointLengthFromRoot, InBlendStiffness);
					}
				}
		);

		bIsValid = true;
	}

	static bool SkinMesh(
		const FBoneSkeletonLayout& InLayout,
		const FManagedArrayCollection& InVertexSkeleton,
		UE::Geometry::FDynamicMesh3& InOutMesh
	)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(PV::BoneBuilder::SkinMesh);

		using namespace UE::AnimationCore;
		using namespace UE::Geometry;

		const TDynamicMeshVertexAttributeExt<int32>* VertexBranchIds = MeshVertexBranchIdsAttribute.GetAttribute(InOutMesh);
		const TDynamicMeshVertexAttributeExt<int32>* VertexBranchPointIds = MeshVertexBranchPointIdsAttribute.GetAttribute(InOutMesh);
		if (VertexBranchIds == nullptr || VertexBranchPointIds == nullptr)
		{
			UE_LOGF(LogProceduralVegetation, Error, "Cannot skin mesh, the per-vertex branch ids the mesher writes are missing.");
			return false;
		}

		const FBranchPointSkinWeights BranchPointWeights(InLayout, InVertexSkeleton, DefaultBlendStiffness);
		if (!BranchPointWeights.IsValid())
		{
			return false;
		}

		FDynamicMeshVertexSkinWeightsAttribute* SkinWeights = new FDynamicMeshVertexSkinWeightsAttribute(&InOutMesh);
		InOutMesh.Attributes()->AttachSkinWeightsAttribute(FSkeletalMeshAttributes::DefaultSkinWeightProfileName, SkinWeights);

		std::atomic<int32> NumUnresolvedVertices = 0;
		ParallelFor(
			InOutMesh.MaxVertexID(),
			[&InOutMesh, &BranchPointWeights, &NumUnresolvedVertices, SkinWeights, VertexBranchIds, VertexBranchPointIds](const int32 VertexID)
				{
					if (!InOutMesh.IsVertex(VertexID))
					{
						return;
					}

					const int32 BranchIndex = VertexBranchIds->GetValue(VertexID);
					const int32 BranchPointIndex = VertexBranchPointIds->GetValue(VertexID);
					if (const FBoneWeights* Weights = BranchPointWeights.Find(BranchIndex, BranchPointIndex))
					{
						SkinWeights->SetValue(VertexID, *Weights);
					}
					else
					{
						NumUnresolvedVertices.fetch_add(1, std::memory_order_relaxed);
					}
				}
		);

		const int32 NumUnresolved = NumUnresolvedVertices.load(std::memory_order_relaxed);
		UE_CLOGF(NumUnresolved > 0, LogProceduralVegetation, Error,
			"%i of %i mesh vertices resolved no bone weights and will render unskinned; their branch ids do not address the meshed skeleton.",
			NumUnresolved, InOutMesh.VertexCount());

		return true;
	}
}

bool FPVBoneBuilder::RecreateOriginalSkeleton(
	const FManagedArrayCollection& InRefinedSkeleton,
	FManagedArrayCollection& OutOriginalSkeleton,
	TArray<int32>* OutRefinedToOriginalPoint
)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVBoneBuilder::RecreateOriginalSkeleton);

	using namespace PV;
	using namespace PV::BoneBuilder::Internal;

	const FPointNjordPixelIndexAttributeConstView RefinedNjordPixelIndex = FPointNjordPixelIndexAttribute::FindAttribute(InRefinedSkeleton);
	const FPointLengthFromRootAttributeConstView RefinedLengthFromRoot = FPointLengthFromRootAttribute::FindAttribute(InRefinedSkeleton);
	const FBranchPointsAttributeConstView RefinedBranchPoints = FBranchPointsAttribute::FindAttribute(InRefinedSkeleton);

	if (!ValidateAttributeCollection(RefinedNjordPixelIndex, RefinedLengthFromRoot, RefinedBranchPoints))
	{
		UE_LOGF(LogProceduralVegetation, Error,
			"Cannot recreate the original skeleton, the refined skeleton is missing its njord pixel index, length from root or branch points.");
		return false;
	}

	const int32 NumRefinedPoints = RefinedNjordPixelIndex.Num();
	TArray<int32> RefinedToOriginalPoint;
	RefinedToOriginalPoint.Init(INDEX_NONE, NumRefinedPoints);

	TArray<int32> PointsToRemove;
	PointsToRemove.Reserve(NumRefinedPoints);

	int32 NumOriginalPoints = 0;
	for (int32 PointIndex = 0; PointIndex < NumRefinedPoints; ++PointIndex)
	{
		if (AttributesHelper::IsOriginalSkeletonPoint(RefinedNjordPixelIndex[PointIndex]))
		{
			RefinedToOriginalPoint[PointIndex] = NumOriginalPoints++;
		}
		else
		{
			PointsToRemove.Add(PointIndex);
		}
	}

	if (NumOriginalPoints == 0)
	{
		UE_LOGF(LogProceduralVegetation, Error,
			"Cannot recreate the original skeleton, none of the refined skeleton's %i points belong to the canonical skeleton.", NumRefinedPoints);
		return false;
	}

	const TArray<FName> GroupsToSkip = {
		GroupNames::FoliageGroup,
		GroupNames::FoliageNamesGroup,
		GroupNames::BonesGroup,
		FGeometryCollection::VerticesGroup,
		FGeometryCollection::FacesGroup,
		FGeometryCollection::GeometryGroup,
		FGeometryCollection::MaterialGroup,
		FTransformCollection::TransformGroup
	};

	for (const FName& GroupName : OutOriginalSkeleton.GroupNames())
	{
		OutOriginalSkeleton.EmptyGroup(GroupName);
	}
	InRefinedSkeleton.CopyTo(&OutOriginalSkeleton, GroupsToSkip);
	OutOriginalSkeleton.RemoveElements(GroupNames::PointGroup, PointsToRemove);

	const FBranchPointsAttributeView OriginalBranchPoints = FBranchPointsAttribute::GetAttribute(OutOriginalSkeleton);
	const int32 NumBranches = OriginalBranchPoints.Num();

	check(NumBranches == RefinedBranchPoints.Num());

	TArray<TPair<float, int32>> SurvivingPoints;
	for (int32 BranchIndex = 0; BranchIndex < NumBranches; ++BranchIndex)
	{
		const TArray<int32>& RefinedPoints = RefinedBranchPoints[BranchIndex];

		SurvivingPoints.Reset();
		SurvivingPoints.Reserve(RefinedPoints.Num());
		for (const int32 RefinedPointIndex : RefinedPoints)
		{
			if (RefinedToOriginalPoint.IsValidIndex(RefinedPointIndex) && RefinedToOriginalPoint[RefinedPointIndex] != INDEX_NONE)
			{
				SurvivingPoints.Emplace(RefinedLengthFromRoot[RefinedPointIndex], RefinedToOriginalPoint[RefinedPointIndex]);
			}
		}
		SurvivingPoints.StableSort([](const TPair<float, int32>& A, const TPair<float, int32>& B)
			{
				return A.Key < B.Key;
			});

		TArray<int32>& BranchPoints = OriginalBranchPoints[BranchIndex];
		BranchPoints.Reset(SurvivingPoints.Num());
		for (const TPair<float, int32>& SurvivingPoint : SurvivingPoints)
		{
			check(SurvivingPoint.Value >= 0 && SurvivingPoint.Value < NumOriginalPoints);
			BranchPoints.Add(SurvivingPoint.Value);
		}
	}

	const FPointPositionAttributeConstView OriginalPosition = FPointPositionAttribute::FindAttribute(OutOriginalSkeleton);
	const FPointScaleAttributeConstView OriginalScale = FPointScaleAttribute::FindAttribute(OutOriginalSkeleton);
	const FPointLengthFromRootAttributeConstView OriginalLengthFromRoot = FPointLengthFromRootAttribute::FindAttribute(OutOriginalSkeleton);
	const FPointNjordPixelIndexAttributeConstView OriginalNjordPixelIndex = FPointNjordPixelIndexAttribute::FindAttribute(OutOriginalSkeleton);
	const FPointBudNumberAttributeConstView OriginalBudNumber = FPointBudNumberAttribute::FindAttribute(OutOriginalSkeleton);

	check(ValidateAttributeCollection(
		OriginalPosition,
		OriginalScale,
		OriginalLengthFromRoot,
		OriginalNjordPixelIndex,
		OriginalBudNumber,
		OriginalBranchPoints
	));
	check(OriginalNjordPixelIndex.Num() == NumOriginalPoints);

	for (int32 PointIndex = 0; PointIndex < NumOriginalPoints; ++PointIndex)
	{
		check(AttributesHelper::IsOriginalSkeletonPoint(OriginalNjordPixelIndex[PointIndex]));
	}

	TArray<TPair<int32, int32>> BudNumberToPoint;
	BudNumberToPoint.Reserve(NumOriginalPoints);
	for (int32 PointIndex = 0; PointIndex < NumOriginalPoints; ++PointIndex)
	{
		BudNumberToPoint.Emplace(OriginalBudNumber[PointIndex], PointIndex);
	}
	BudNumberToPoint.Sort([](const TPair<int32, int32>& A, const TPair<int32, int32>& B)
		{
			return A.Key < B.Key;
		});

	int32 NumDuplicateBudNumbers = 0;
	for (int32 i = 1; i < BudNumberToPoint.Num(); ++i)
	{
		if (BudNumberToPoint[i].Key != BudNumberToPoint[i - 1].Key)
		{
			continue;
		}

		++NumDuplicateBudNumbers;
		UE_CLOGF(NumDuplicateBudNumbers <= MaxLoggedDuplicateBudNumbers, LogProceduralVegetation, Error,
			"Recreated skeleton points %i and %i both carry bud number %i. Their njord pixel indices share a bucket, so at least "
			"one canonical point will be dropped and get no bone. Check the last stage that wrote budNumber.",
			BudNumberToPoint[i - 1].Value, BudNumberToPoint[i].Value, BudNumberToPoint[i].Key);
	}
	ensureMsgf(NumDuplicateBudNumbers == 0,
		TEXT("%d duplicate bud numbers on the recreated skeleton; see the log for the offending point indices."), NumDuplicateBudNumbers);

	if (OutRefinedToOriginalPoint == nullptr)
	{
		return true;
	}

	if (NumDuplicateBudNumbers > 0)
	{
		return false;
	}

	*OutRefinedToOriginalPoint = MoveTemp(RefinedToOriginalPoint);

	return true;
}

bool FPVBoneBuilder::CreateBones(FManagedArrayCollection& InOutOriginalSkeleton, const FPVBoneBuilderParams& InParams)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVBoneBuilder::CreateBones);

	using namespace PV::Facades;

	const int32 NumPreviousBones = InOutOriginalSkeleton.NumElements(PV::GroupNames::BonesGroup);

	FBoneFacade::DefineSchema(InOutOriginalSkeleton);
	FBoneFacade BoneFacade(InOutOriginalSkeleton);

	TArray<PV::Facades::FBoneNode> Bones;
	if (!BoneFacade.CreateBoneData(Bones, InParams.ReductionStrength, InParams.MaxBoneArcLength))
	{
		UE_LOGF(LogProceduralVegetation, Error, "Cannot create bones, the bone hierarchy could not be built.");
		return false;
	}

	BoneFacade.SetBoneDataToCollection(Bones);

	UE_CLOGF(NumPreviousBones > 0, LogProceduralVegetation, Verbose,
		"Replaced a bone hierarchy of %i bones with a rebuilt one of %i.", NumPreviousBones, Bones.Num());

	return true;
}

bool FPVBoneBuilder::SkinLODs(const FManagedArrayCollection& InOriginalSkeleton, TArrayView<FPVLODData> InOutLODs)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVBoneBuilder::SkinLODs);

	using namespace PV::BoneBuilder::Internal;

	const PV::Facades::FBoneFacade BoneFacade(InOriginalSkeleton);
	const TArray<PV::Facades::FBoneNode> Bones = BoneFacade.GetBoneDataFromCollection();
	if (Bones.IsEmpty())
	{
		UE_LOGF(LogProceduralVegetation, Error, "Cannot skin LODs, the original skeleton carries no bones.");
		return false;
	}

	const FBoneSkeletonLayout BoneLayout(InOriginalSkeleton, Bones);
	if (!BoneLayout.IsValid())
	{
		return false;
	}

	bool bSkinnedEveryLOD = true;
	for (int32 LODIndex = 0; LODIndex < InOutLODs.Num(); ++LODIndex)
	{
		FPVLODData& LOD = InOutLODs[LODIndex];
		if (!LOD.IsValid())
		{
			UE_LOGF(LogProceduralVegetation, Error, "Cannot skin LOD %i, it carries no mesh or no skeleton.", LODIndex);
			bSkinnedEveryLOD = false;
			continue;
		}

		if (!SkinMesh(BoneLayout, LOD.GetSkeletonCollection(), *LOD.Mesh))
		{
			UE_LOGF(LogProceduralVegetation, Error, "Failed to skin LOD %i.", LODIndex);
			bSkinnedEveryLOD = false;
		}
	}

	return bSkinnedEveryLOD;
}

bool FPVBoneBuilder::BuildAndSkin(UPVMeshData& InOutMeshData, const FPVBoneBuilderParams& InParams)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVBoneBuilder::BuildAndSkin);

	if (InOutMeshData.NumLODs() == 0)
	{
		UE_LOGF(LogProceduralVegetation, Error, "Cannot build bones, the input has no LODs to build them from.");
		return false;
	}

	const FPVLODData& HighestLOD = InOutMeshData.GetLOD(0);
	if (!HighestLOD.IsValid())
	{
		UE_LOGF(LogProceduralVegetation, Error, "Cannot build bones, LOD 0 carries no mesh or no skeleton.");
		return false;
	}

	FManagedArrayCollection OriginalSkeleton;
	if (!RecreateOriginalSkeleton(HighestLOD.GetSkeletonCollection(), OriginalSkeleton))
	{
		return false;
	}

	if (!CreateBones(OriginalSkeleton, InParams))
	{
		return false;
	}

	InOutMeshData.Initialize(MoveTemp(OriginalSkeleton));

	return SkinLODs(InOutMeshData.GetCollection(), InOutMeshData.GetMutableLODs());
}

TArray<UE::AnimationCore::FBoneWeights> FPVBoneBuilder::SkinCollectionVertices(
	const FManagedArrayCollection& InSkeleton,
	const TConstArrayView<PV::Facades::FBoneNode> InBones,
	const float InBlendStiffness
)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVBoneBuilder::SkinCollectionVertices);

	using namespace UE::AnimationCore;
	using namespace PV::BoneBuilder::Internal;

	const PV::FVerticesBranchIdsAttributeConstView VertexBranchIds = PV::FVerticesBranchIdsAttribute::FindAttribute(InSkeleton);
	const PV::FVerticesBranchPointIdsAttributeConstView VertexBranchPointIds = PV::FVerticesBranchPointIdsAttribute::FindAttribute(InSkeleton);
	if (!VertexBranchIds.IsValid() || !VertexBranchPointIds.IsValid())
	{
		UE_LOGF(LogProceduralVegetation, Error, "Cannot skin collection vertices, the per-vertex branch ids are missing from the Vertices group.");
		return {};
	}

	const FBoneSkeletonLayout BoneLayout(InSkeleton, InBones);
	const FBranchPointSkinWeights BranchPointWeights(BoneLayout, InSkeleton, InBlendStiffness);
	if (!BranchPointWeights.IsValid())
	{
		return {};
	}

	const int32 NumVertices = InSkeleton.NumElements(FGeometryCollection::VerticesGroup);

	TArray<FBoneWeights> VertexBoneWeights;
	VertexBoneWeights.SetNum(NumVertices);
	ParallelFor(
		NumVertices,
		[&BranchPointWeights, &VertexBoneWeights, VertexBranchIds, VertexBranchPointIds](const int32 VertexIndex)
			{
				const int32 BranchIndex = VertexBranchIds[VertexIndex];
				const int32 BranchPointIndex = VertexBranchPointIds[VertexIndex];
				if (const FBoneWeights* Weights = BranchPointWeights.Find(BranchIndex, BranchPointIndex))
				{
					VertexBoneWeights[VertexIndex] = *Weights;
				}
				else
				{
					ensureMsgf(false, TEXT("No weight assigned to vertex index %d, which reports point %d of branch %d"),
						VertexIndex, BranchPointIndex, BranchIndex);
				}
			}
	);

	return VertexBoneWeights;
}
