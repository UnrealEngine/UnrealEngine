// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PVFoliage.h"

#include "ProceduralVegetationModule.h"

#include "Facades/PVBranchFacade.h"
#include "Facades/PVFoliageFacade.h"

#include "Helpers/PVDistributionHelper.h"
#include "Helpers/PVUtilities.h"

#include "Math/StaticSpatialIndex.h"

#include "Utils/PVAttributes.h"
#include "Utils/PVFloatRamp.h"

using namespace PV::DistributionConditionUtils;
using PV::DistributionConditionUtils::FConditionAttributes;

namespace PVFoliage
{
	static void RecomputeBranchFoliageIds(PV::Facades::FFoliageFacade& FoliageFacade)
	{
		// Re-calculate Foliage IDs for each branch
		TMap<int32, TArray<int32>> BranchIndexToFoliageIDs;
		for (int32 i = 0; i < FoliageFacade.NumFoliageEntries(); ++i)
		{
			const int32 BranchIndex = FoliageFacade.GetFoliageBranchId(i);
			TArray<int32>& IDs = BranchIndexToFoliageIDs.FindOrAdd(BranchIndex);
			IDs.Add(i);
		}
		for (const TPair<int32, TArray<int32>>& Pair : BranchIndexToFoliageIDs)
		{
			const int32 BranchId = Pair.Key;
			const TArray<int32>& FoliageIDs = Pair.Value;
			FoliageFacade.SetFoliageIdsArray(BranchId, FoliageIDs);
		}
	}

	static int32 FindPaletteOffset(const PV::Facades::FFoliageFacade& InFacade, const TArray<FPVFoliageInfo>& InPalette)
	{
		const TArray<FString> MeshPaths = InFacade.GetFoliageMeshPaths();

		const int32 PaletteOffset = MeshPaths.Num() - InPalette.Num();

		if (PaletteOffset < 0)
		{
			return INDEX_NONE;
		}

		for (int32 PaletteIndex = 0; PaletteIndex < InPalette.Num(); ++PaletteIndex)
		{
			if (MeshPaths[PaletteOffset + PaletteIndex] != InPalette[PaletteIndex].Mesh.ToString())
			{
				return INDEX_NONE;
			}
		}

		return PaletteOffset;
	}

	static TArray<PV::DistributionHelper::FAttachmentPoint> FilterOverlappingPoints(
		PV::FFoliagePivotPointAttributeConstView PivotPointsAttribute,
		const TArray<PV::DistributionHelper::FAttachmentPoint>& AttachmentPoints,
		float ChainMaskDistance
	)
	{
		const int32 NumExistingPoints = PivotPointsAttribute.Num();
		if (NumExistingPoints == 0 || ChainMaskDistance <= 0)
		{
			return AttachmentPoints;
		}

		using FSpatialIndex = TStaticSpatialIndexRTree<
			int32,
			FStaticSpatialIndex::TNodeSorterNoSort<FStaticSpatialIndex::FSpatialIndexProfile3D>,
			FStaticSpatialIndex::FSpatialIndexProfile3D
		>;

		const float MaskRadius = ChainMaskDistance * 0.5f;

		TArray<TPair<FBox, int32>> IndexElements;
		IndexElements.Reserve(NumExistingPoints);
		for (int32 i = 0; i < NumExistingPoints; ++i)
		{
			const FVector Center(PivotPointsAttribute[i]);
			IndexElements.Emplace(FBox(Center - MaskRadius, Center + MaskRadius), i);
		}

		FSpatialIndex SpatialIndex;
		SpatialIndex.Init(MoveTemp(IndexElements));

		TArray<PV::DistributionHelper::FAttachmentPoint> FilteredAttachmentPoints;
		FilteredAttachmentPoints.Reserve(AttachmentPoints.Num());

		for (const auto& AP : AttachmentPoints)
		{
			bool bOverlaps = false;

			// The sphere query prunes the tree to candidates whose AABB intersects
			// the query sphere. The exact sphere-sphere check below rejects the
			// false positives that arise at AABB corners.
			SpatialIndex.ForEachIntersectingElement(
				FStaticSpatialIndex::FSphere(FVector(AP.Position), MaskRadius),
				[&](int32 PointIndex) -> bool
				{
					if (FVector3f::DistSquared(AP.Position, PivotPointsAttribute[PointIndex]) < FMath::Square(ChainMaskDistance))
					{
						bOverlaps = true;
						return false; // stops iteration early
					}
					return true;
				});

			if (!bOverlaps)
			{
				FilteredAttachmentPoints.Add(AP);
			}
		}

		return FilteredAttachmentPoints;
	}

	static void DistributeFoliageEntries(
		FManagedArrayCollection& OutCollection,
		const TArray<FPVFoliageInfo>& FoliageInfos,
		const TArray<PV::DistributionHelper::FAttachmentPoint>& AttachmentPoints,
		const FPVDistributionConditionParams& DistributionConditions,
		const FRandomStream& RandomStream,
		const float ChainMaskDistance,
		const int32 FirstInstanceID
	)
	{
		PV::Facades::FFoliageFacade FoliageFacadeOutput(OutCollection);

		const int32 FoliageInfosIndexOffset = FoliageFacadeOutput.AppendFoliageInfos(FoliageInfos);
		auto IsValidCandidate = [&](int32 CandidateIndex)
			{
				return FoliageInfos.IsValidIndex(CandidateIndex);
			};

		auto GetCandidateValue = [&](int32 CandidateIndex, EPVDistributionCondition Condition) -> float
			{
				return ConditionPicker::GetAttributeValue(FoliageInfos[CandidateIndex].Attributes, Condition);
			};

		const PV::FFoliagePivotPointAttributeAccessor PivotPointsAttribute(OutCollection);

		int32 NextInstanceID = FMath::Max(FoliageFacadeOutput.GetNextInstanceID(), FirstInstanceID);

		const TArray<PV::DistributionHelper::FAttachmentPoint> FilteredAttachmentPoints = PVFoliage::FilterOverlappingPoints(
			PivotPointsAttribute.GetConstView(),
			AttachmentPoints,
			ChainMaskDistance
		);

		for (const auto& AttachmentPoint : FilteredAttachmentPoints)
		{
			if (FMath::Abs(AttachmentPoint.Scale) <= UE_KINDA_SMALL_NUMBER)
			{
				continue;
			}

			const int32 PickedFoliageIndex = ConditionPicker::PickCandidateIndex(
				FoliageInfos.Num(),
				DistributionConditions,
				AttachmentPoint.ConditionSample,
				RandomStream,
				GetCandidateValue,
				IsValidCandidate);

			if (PickedFoliageIndex == INDEX_NONE)
			{
				continue;
			}

			if (!FoliageInfos[PickedFoliageIndex].bUseAsMask && PV::Utilities::DoesAssetExist(FoliageInfos[PickedFoliageIndex].Mesh.ToSoftObjectPath()))
			{
				const int32 NewIndex = PivotPointsAttribute.AddElements(1);
				FoliageFacadeOutput.SetFoliageEntry(NewIndex, {
					.NameId = PickedFoliageIndex + FoliageInfosIndexOffset,
					.BranchId = AttachmentPoint.BranchIndex,
					.PivotPoint = AttachmentPoint.Position,
					.UpVector = AttachmentPoint.UpDirection,
					.NormalVector = AttachmentPoint.NormalDirection,
					.Scale = AttachmentPoint.Scale,
					.LengthFromRoot = AttachmentPoint.LengthFromRoot,
					.ConditionUpAlignment = AttachmentPoint.ConditionSample.UpAlignment,
					.ConditionTip = AttachmentPoint.ConditionSample.Tip,
					.ConditionLight = AttachmentPoint.ConditionSample.Light,
					.ConditionScale = AttachmentPoint.ConditionSample.Scale,
					.ConditionHealth = AttachmentPoint.ConditionSample.Health,
					.ConditionHeight = AttachmentPoint.ConditionSample.Height,
					.ConditionGeneration = AttachmentPoint.ConditionSample.Generation,
					.InstanceID = NextInstanceID++
				});
			}
		}

		RecomputeBranchFoliageIds(FoliageFacadeOutput);
	}

	static FNormalizedPointCaches BuildNormalizedPointCaches(
		const FManagedArrayCollection& OutCollection,
		const FPVDistributionConditionParams& DistributionConditions,
		TArray<float> PScalesOverride = {}
	)
	{
		FNormalizedPointCaches NormalizedPointCaches;
		FNormalizationInputs Inputs;
		Inputs.bComputePScales    = DistributionConditions.IsActiveCondition(EPVDistributionCondition::Scale);
		Inputs.bComputeLight      = DistributionConditions.IsActiveCondition(EPVDistributionCondition::Light);
		Inputs.bComputeHealth     = DistributionConditions.IsActiveCondition(EPVDistributionCondition::Health);
		Inputs.bComputeHeight     = DistributionConditions.IsActiveCondition(EPVDistributionCondition::Height);
		Inputs.bComputeGeneration = DistributionConditions.IsActiveCondition(EPVDistributionCondition::Generation);
		Inputs.PScalesOverride    = MoveTemp(PScalesOverride);

		BuildNormalizedPointCaches(OutCollection, Inputs, NormalizedPointCaches);
		return NormalizedPointCaches;
	}
};

void FPVFoliage::DistributeFoliageWithHormoneBasedSettings(
	FManagedArrayCollection& OutCollection,
	const FManagedArrayCollection& FoliageCollection,
	const FHormoneSettings::FDistributionSettings& DistributionSettings,
	const FHormoneSettings::FScaleSettings& ScaleSettings,
	const FHormoneSettings::FAxilSettings& AxilSettings,
	const FHormoneSettings::FPhyllotaxySettings& PhyllotaxySettings,
	const FPVDistributionVectorParams& VectorSettings,
	const FPVDistributionConditionParams& DistributionConditions,
	const int32 RandomSeed,
	float ChainMaskDistance,
	float TrunkOffset,
	int32 InFirstInstanceID
)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(PVFoliage::DistributeFoliageWithHormoneBasedSettings);

	if (!(DistributionSettings.InstanceSpacingRamp && ScaleSettings.ScaleRamp && AxilSettings.AxilAngleRamp))
	{
		return;
	}

	const PV::Facades::FFoliageFacade FoliagePaletteFacade(FoliageCollection);
	if (const int32 NumFoliageMeshes = FoliagePaletteFacade.NumFoliageInfo(); NumFoliageMeshes == 0)
	{
		UE_LOGF(LogProceduralVegetation, Warning, "There are no foliage meshes available in input for distribution");
		return;
	}

	TArray<float> PScalesOverride;
	if (DistributionConditions.IsActiveCondition(EPVDistributionCondition::Scale))
	{
		const PV::FPointScaleAttributeConstView PointScaleAttribute = PV::FPointScaleAttribute::GetAttribute(OutCollection);
		const PV::FBudHormoneLevelsAttributeConstView BudHormoneLevels    = PV::FBudHormoneLevelsAttribute::GetAttribute(OutCollection);
		PScalesOverride = PV::HormoneDistributionHelper::RemapPScalesToEthyleneThreshold(
			PointScaleAttribute,
			BudHormoneLevels,
			DistributionSettings.EthyleneThreshold);
	}

	const FNormalizedPointCaches NormalizedPointCaches = PVFoliage::BuildNormalizedPointCaches(
		OutCollection, DistributionConditions, MoveTemp(PScalesOverride));

	FRandomStream RandomStream;
	RandomStream.Initialize(RandomSeed);

	TArray<PV::DistributionHelper::FAttachmentPoint> AttachmentPoints;
	ComputeHormoneBasedAttachmentPoints(
		OutCollection,
		NormalizedPointCaches,
		DistributionSettings,
		ScaleSettings,
		AxilSettings,
		PhyllotaxySettings,
		VectorSettings,
		RandomStream,
		TrunkOffset,
		AttachmentPoints
	);

	PVFoliage::DistributeFoliageEntries(
		OutCollection,
		FoliagePaletteFacade.GetFoliageInfos(),
		AttachmentPoints,
		DistributionConditions,
		RandomStream,
		ChainMaskDistance,
		InFirstInstanceID
	);
}

int32 FPVFoliage::GetChainNextInstanceID(const TConstArrayView<FPVLODData> InLODs)
{
	int32 NextInstanceID = 0;
	for (const FPVLODData& LOD : InLODs)
	{
		if (LOD.Skeleton.IsValid())
		{
			NextInstanceID = FMath::Max(NextInstanceID, LOD.MakeFoliageFacade().GetNextInstanceID());
		}
	}

	return NextInstanceID;
}

void FPVFoliage::BuildLODArcTable(const FPVLODData& InLOD, PV::DistributionHelper::FBranchArcTable& OutArcs)
{
	const FManagedArrayCollection& Collection = InLOD.GetSkeletonCollection();

	if (InLOD.HasMeshedPointsMask())
	{
		PV::DistributionHelper::BuildBranchArcTable(Collection, InLOD.MeshedPoints, OutArcs);
	}
	else
	{
		PV::DistributionHelper::BuildBranchArcTable(Collection, OutArcs);
	}
}

PV::DistributionHelper::FReprojectionStats FPVFoliage::ProjectFoliageToLOD(
	const FPVLODData& InSourceLOD,
	FPVLODData& InOutTargetLOD,
	const TArray<FPVFoliageInfo>& InPalette,
	const int32 InTargetLODIndex,
	const PV::DistributionHelper::FBranchArcTable* InSourceArcs
)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVFoliage::ProjectFoliageToLOD);

	PV::DistributionHelper::FReprojectionStats Stats;

	if (!InSourceLOD.Skeleton.IsValid() || !InOutTargetLOD.Skeleton.IsValid())
	{
		return Stats;
	}

	if (!ensureMsgf(InSourceLOD.Skeleton != InOutTargetLOD.Skeleton,
		TEXT("LOD %d shares its skeleton with the LOD foliage was distributed on"), InTargetLODIndex))
	{
		return Stats;
	}

	const PV::Facades::FFoliageFacade SourceFacade = InSourceLOD.MakeFoliageFacade();
	if (!SourceFacade.IsValid())
	{
		return Stats;
	}

	const int32 NumSourceInstances = SourceFacade.NumFoliageEntries();

	if (NumSourceInstances == 0 || InPalette.IsEmpty())
	{
		return Stats;
	}

	const int32 SourcePaletteOffset = PVFoliage::FindPaletteOffset(SourceFacade, InPalette);
	if (SourcePaletteOffset == INDEX_NONE)
	{
		UE_LOGF(LogProceduralVegetation, Warning,
			"LOD %d receives no foliage: the %d palette rows the distributor ran with are not the last rows of the %d "
			"the distributed LOD carries, so none of its instances can be traced back to this palette",
			InTargetLODIndex, InPalette.Num(), SourceFacade.NumFoliageNames());

		return Stats;
	}

	const FPVLODData& ReadOnlyTargetLOD = InOutTargetLOD;
	TArray<int32> TargetInstanceIDToIndex;
	ReadOnlyTargetLOD.MakeFoliageFacade().BuildInstanceIDLookup(TargetInstanceIDToIndex);

	const TManagedArray<int32>& SourceInstanceIDs = SourceFacade.GetInstanceIDs();
	const TManagedArray<int32>& SourceNameIds = SourceFacade.GetFoliageNameIDs();

	TArray<int32> SelectedIndices;
	SelectedIndices.Reserve(NumSourceInstances);

	for (int32 SourceIndex = 0; SourceIndex < NumSourceInstances; ++SourceIndex)
	{
		const int32 InstanceID = SourceInstanceIDs[SourceIndex];

		if (InstanceID < 0 || SourceNameIds[SourceIndex] < SourcePaletteOffset)
		{
			continue;
		}

		if (TargetInstanceIDToIndex.IsValidIndex(InstanceID) && TargetInstanceIDToIndex[InstanceID] != INDEX_NONE)
		{
			continue;
		}

		SelectedIndices.Add(SourceIndex);
	}

	if (SelectedIndices.IsEmpty())
	{
		return Stats;
	}

	PV::Facades::FFoliageFacade TargetFacade = InOutTargetLOD.MakeFoliageFacade();
	if (!TargetFacade.IsValid())
	{
		return Stats;
	}

	FManagedArrayCollection& TargetCollection = InOutTargetLOD.GetMutableSkeletonCollection();

	const int32 TargetPaletteOffset = TargetFacade.AppendFoliageInfos(InPalette);
	ensureMsgf(TargetFacade.NumFoliageNames() == TargetPaletteOffset + InPalette.Num(),
		TEXT("LOD %d took %d palette rows at offset %d but its FoliageNames group holds %d"),
		InTargetLODIndex, InPalette.Num(), TargetPaletteOffset, TargetFacade.NumFoliageNames());

	const int32 FirstAppendedIndex = TargetFacade.AppendEntriesFrom(SourceFacade, SelectedIndices, TargetPaletteOffset - SourcePaletteOffset);
	if (!ensureMsgf(FirstAppendedIndex != INDEX_NONE, TEXT("LOD %d could not receive %d foliage entries"),
		InTargetLODIndex, SelectedIndices.Num()))
	{
		return Stats;
	}

	PV::DistributionHelper::FBranchArcTable BuiltSourceArcs;
	if (!InSourceArcs)
	{
		BuildLODArcTable(InSourceLOD, BuiltSourceArcs);
	}

	PV::DistributionHelper::FBranchArcTable TargetArcs;
	BuildLODArcTable(InOutTargetLOD, TargetArcs);

	Stats = PV::DistributionHelper::ReprojectFoliagePivots(
		TargetCollection,
		InSourceArcs ? *InSourceArcs : BuiltSourceArcs,
		TargetArcs,
		FirstAppendedIndex,
		SelectedIndices.Num());

	PVFoliage::RecomputeBranchFoliageIds(TargetFacade);

	if (const int32 NumFailed = Stats.NumFailed(); NumFailed > 0)
	{
		UE_LOGF(LogProceduralVegetation, Warning,
			"LOD %d: %d of %d foliage instances kept their distributed pivot because they could not be re-projected "
			"(%d name a branch the LOD does not describe, %d sit on a polyline of fewer than two points)",
			InTargetLODIndex, NumFailed, SelectedIndices.Num(),
			Stats.NumMissingBranch, Stats.NumDegenerate);
	}

	return Stats;
}

void FPVFoliage::DistributeFoliageWithParametricSettings(
	FManagedArrayCollection& OutCollection,
	const FManagedArrayCollection& FoliageCollection,
	const FParametricSettings::FSpacingSettings& SpacingSettings,
	const FParametricSettings::FPhyllotaxySettings& PhyllotaxySettings,
	const FParametricSettings::FAngleSettings& AngleSettings,
	const FParametricSettings::FScaleSettings& ScaleSettings,
	const FPVDistributionVectorParams& VectorSettings,
	const FPVDistributionConditionParams& DistributionConditions,
	const int32 RandomSeed,
	float ChainMaskDistance,
	float TrunkOffset,
	int32 InFirstInstanceID
)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(PVFoliage::DistributeFoliageWithParametricSettings);

	if (!(SpacingSettings.SpacingRamp && AngleSettings.AxilAngleRamp && ScaleSettings.ScaleRamp))
	{
		return;
	}

	const PV::Facades::FFoliageFacade FoliagePaletteFacade(FoliageCollection);
	if (const int32 NumFoliageMeshes = FoliagePaletteFacade.NumFoliageInfo(); NumFoliageMeshes == 0)
	{
		UE_LOGF(LogProceduralVegetation, Warning, "There are no foliage meshes available in input for distribution");
		return;
	}

	TArray<float> PScalesOverride;
	if (DistributionConditions.IsActiveCondition(EPVDistributionCondition::Scale))
	{
		const PV::FBranchPointsAttributeConstView BranchPointsAttribute       = PV::FBranchPointsAttribute::GetAttribute(OutCollection);
		const PV::FPointLengthFromRootAttributeConstView PointLengthFromRootAttribute = PV::FPointLengthFromRootAttribute::GetAttribute(OutCollection);
		const PV::FPointScaleAttributeConstView PointScaleAttribute          = PV::FPointScaleAttribute::GetAttribute(OutCollection);
		PScalesOverride = PV::ParametricDistributionHelper::RemapPScalesToGradientRange(
			BranchPointsAttribute,
			PointLengthFromRootAttribute,
			PointScaleAttribute,
			SpacingSettings.RelativeStart,
			SpacingSettings.RelativeEnd);
	}

	const FNormalizedPointCaches NormalizedPointCaches = PVFoliage::BuildNormalizedPointCaches(
		OutCollection, DistributionConditions, MoveTemp(PScalesOverride));

	FRandomStream RandomStream;
	RandomStream.Initialize(RandomSeed);

	TArray<PV::DistributionHelper::FAttachmentPoint> AttachmentPoints;
	ComputeAttachmentPoints(
		OutCollection,
		NormalizedPointCaches,
		SpacingSettings,
		PhyllotaxySettings,
		AngleSettings,
		ScaleSettings,
		VectorSettings,
		RandomSeed,
		TrunkOffset,
		AttachmentPoints
	);

	PVFoliage::DistributeFoliageEntries(
		OutCollection,
		FoliagePaletteFacade.GetFoliageInfos(),
		AttachmentPoints,
		DistributionConditions,
		RandomStream,
		ChainMaskDistance,
		InFirstInstanceID
	);
}
