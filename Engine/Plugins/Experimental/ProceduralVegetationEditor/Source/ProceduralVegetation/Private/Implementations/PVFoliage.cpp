// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVFoliage.h"

#include "ProceduralVegetationModule.h"
#include "Utils/PVFloatRamp.h"
#include "Algo/RandomShuffle.h"

#include "Facades/PVAttributesNames.h"
#include "Facades/PVBranchFacade.h"
#include "Facades/PVBudVectorsFacade.h"
#include "Facades/PVFoliageFacade.h"
#include "Facades/PVPointFacade.h"
#include "Helpers/PVFoliageHelper.h"
#include "Helpers/PVPhyllotaxyHelper.h"

using namespace PV::DistributionConditionUtils;
using PV::DistributionConditionUtils::FConditionAttributes;

void FPVFoliage::DistributeFoliageWithHormoneBasedSettings(
	FManagedArrayCollection& OutCollection,
	const FManagedArrayCollection& FoliageCollection,
	const FHormoneSettings::FDistributionSettings& DistributionSettings,
	const FHormoneSettings::FScaleSettings& ScaleSettings,
	const FHormoneSettings::FAxilSettings& AxilSettings,
	const FHormoneSettings::FPhyllotaxySettings& PhyllotaxySettings,
	const FPVFoliageDistributionVectorSettings& VectorSettings,
	const int32 RandomSeed,
	const FPVFoliageDistributionConditions& DistributionConditions)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(PVFoliage::DistributeFoliageWithHormoneBasedSettings);

	if (!(DistributionSettings.InstanceSpacingRamp && ScaleSettings.ScaleRamp && AxilSettings.AxilAngleRamp))
	{
		return;
	}

	PV::Facades::FFoliageFacade FoliageFacadeOutput(OutCollection);
	PV::Facades::FFoliageFacade FoliagePaletteFacade(FoliageCollection);

	if (const int32 NumFoliageMeshes = FoliagePaletteFacade.NumFoliageInfo(); NumFoliageMeshes == 0)
	{
		UE_LOGF(LogProceduralVegetation, Warning, "There are no foliage meshes available in input for distribution");
		return;
	}

	FoliageFacadeOutput.SetFoliageInfos(FoliagePaletteFacade.GetFoliageInfos());

	FRandomStream RandomStream;
	RandomStream.Initialize(RandomSeed);

	FNormalizedPointCaches NormalizedPointCaches;
	FBuildOptions BuildOptions;
	BuildOptions.bComputePScales = DistributionConditions.IsActiveCondition(EFoliageDistributionCondition::Scale);
	BuildOptions.bComputeLight = DistributionConditions.IsActiveCondition(EFoliageDistributionCondition::Light);
	BuildOptions.bComputeHealth = DistributionConditions.IsActiveCondition(EFoliageDistributionCondition::Health);

	BuildNormalizedPointCaches(
		OutCollection,
		BuildOptions,
		NormalizedPointCaches);

	OutCollection.EmptyGroup(PV::GroupNames::FoliageGroup);

	// Collect non-empty mesh name indices
	const TArray<FString>& FoliageMeshNames = FoliagePaletteFacade.GetFoliageNames();
	TArray<int32> NonEmptyFoliageMeshNameIndices;
	NonEmptyFoliageMeshNameIndices.Reserve(FoliageMeshNames.Num());

	for (int32 i = 0; i < FoliageMeshNames.Num(); ++i)
	{
		if (!FoliageMeshNames[i].IsEmpty())
		{
			NonEmptyFoliageMeshNameIndices.Add(i);
		}
	}

	if (NonEmptyFoliageMeshNameIndices.Num() == 0)
	{
		return;
	}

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
		AttachmentPoints);

	const int32 NumFoliageInfo = FoliagePaletteFacade.NumFoliageInfo();
	const TArray<FPVFoliageInfo>& FoliageInfos = FoliagePaletteFacade.GetFoliageInfos();

	auto IsValidCandidate = [&](int32 CandidateIndex)
		{
			return FoliageInfos.IsValidIndex(CandidateIndex) && FoliageInfos[CandidateIndex].IsValid();
		};

	auto GetCandidateValue = [&](int32 CandidateIndex, EFoliageDistributionCondition Condition) -> float
		{
			return FoliageInfos[CandidateIndex].Attributes.GetAttributeValue(Condition);
		};


	// Set foliage entries
	TManagedArrayAccessor<FVector3f> PivotPointsAttribute(OutCollection, PV::AttributeNames::FoliagePivotPoint,
		PV::GroupNames::FoliageGroup);

	for (const auto& AttachmentPoint : AttachmentPoints)
	{
		const int32 PickedFoliageIndex = ConditionPicker::PickCandidateIndex(
			NumFoliageInfo, DistributionConditions, AttachmentPoint.ConditionSample, RandomStream, GetCandidateValue, IsValidCandidate);

		if (PickedFoliageIndex == INDEX_NONE) continue;

		const int32 NewIndex = PivotPointsAttribute.AddElements(1);
		FoliageFacadeOutput.SetFoliageEntry(NewIndex, {
			.NameId = PickedFoliageIndex,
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
			.ConditionHealth = AttachmentPoint.ConditionSample.Health
		});
	}

	// Re-calculate Foliage IDs for each branch
	TMap<int32, TArray<int32>> BranchIndexToFoliageIDs;
	for (int32 i = 0; i < FoliageFacadeOutput.NumFoliageEntries(); ++i)
	{
		const int32 BranchIndex = FoliageFacadeOutput.GetFoliageEntry(i).BranchId;
		TArray<int32>& IDs = BranchIndexToFoliageIDs.FindOrAdd(BranchIndex);
		IDs.Add(i);
	}
	for (const TPair<int32, TArray<int32>>& Pair : BranchIndexToFoliageIDs)
	{
		int32 BranchId = Pair.Key;
		const TArray<int32>& FoliageIDs = Pair.Value;
		FoliageFacadeOutput.SetFoliageIdsArray(BranchId, FoliageIDs);
	}
}

void FPVFoliage::DistributeFoliageWithParametricSettings(
	FManagedArrayCollection& OutCollection,
	const FManagedArrayCollection& FoliageCollection,
	const FParametricSettings::FSpacingSettings& SpacingSettings,
	const FParametricSettings::FPhyllotaxySettings& PhyllotaxySettings,
	const FParametricSettings::FAngleSettings& AngleSettings,
	const FParametricSettings::FScaleSettings& ScaleSettings,
	const FPVFoliageDistributionVectorSettings& VectorSettings,
	const int32 RandomSeed,
	const FPVFoliageDistributionConditions& DistributionConditions)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(PVFoliage::DistributeFoliageWithParametricSettings);

	if (!(SpacingSettings.SpacingRamp && AngleSettings.AxilAngleRamp && ScaleSettings.ScaleRamp))
	{
		return;
	}

	PV::Facades::FFoliageFacade FoliageFacadeOutput(OutCollection);
	PV::Facades::FFoliageFacade FoliagePaletteFacade(FoliageCollection);

	if (const int32 NumFoliageMeshes = FoliagePaletteFacade.NumFoliageInfo(); NumFoliageMeshes == 0)
	{
		UE_LOGF(LogProceduralVegetation, Warning, "There are no foliage meshes available in input for distribution");
		return;
	}

	FoliageFacadeOutput.SetFoliageInfos(FoliagePaletteFacade.GetFoliageInfos());

	FRandomStream RandomStream;
	RandomStream.Initialize(RandomSeed);

	FNormalizedPointCaches NormalizedPointCaches;
	FBuildOptions BuildOptions;
	BuildOptions.bComputePScales = DistributionConditions.IsActiveCondition(EFoliageDistributionCondition::Scale);
	BuildOptions.bComputeLight = DistributionConditions.IsActiveCondition(EFoliageDistributionCondition::Light);
	BuildOptions.bComputeHealth = DistributionConditions.IsActiveCondition(EFoliageDistributionCondition::Health);

	BuildNormalizedPointCaches(
		OutCollection,
		BuildOptions,
		NormalizedPointCaches);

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
		AttachmentPoints);

	OutCollection.EmptyGroup(PV::GroupNames::FoliageGroup);

	const int32 NumFoliageInfo = FoliagePaletteFacade.NumFoliageInfo();
	const TArray<FPVFoliageInfo>& FoliageInfos = FoliagePaletteFacade.GetFoliageInfos();

	auto IsValidCandidate = [&](int32 CandidateIndex)
		{
			return FoliageInfos.IsValidIndex(CandidateIndex) && FoliageInfos[CandidateIndex].IsValid();
		};

	auto GetCandidateValue = [&](int32 CandidateIndex, EFoliageDistributionCondition Condition) -> float
		{
			return FoliageInfos[CandidateIndex].Attributes.GetAttributeValue(Condition);
		};

	TManagedArrayAccessor<FVector3f> PivotPointsAttribute(OutCollection, PV::AttributeNames::FoliagePivotPoint,
		PV::GroupNames::FoliageGroup);

	for (const auto& AttachmentPoint : AttachmentPoints)
	{
		const int32 PickedFoliageIndex = ConditionPicker::PickCandidateIndex(
			NumFoliageInfo,
			DistributionConditions,
			AttachmentPoint.ConditionSample,
			RandomStream,
			GetCandidateValue,
			IsValidCandidate);

		if (PickedFoliageIndex == INDEX_NONE)
		{
			continue;
		}

		const int32 NewIndex = PivotPointsAttribute.AddElements(1);
		FoliageFacadeOutput.SetFoliageEntry(NewIndex, {
			.NameId = PickedFoliageIndex,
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
			.ConditionHealth = AttachmentPoint.ConditionSample.Health
		});
	}

	// Re-calculate Foliage IDs for each branch
	TMap<int32, TArray<int32>> BranchIndexToFoliageIDs;
	for (int32 i = 0; i < FoliageFacadeOutput.NumFoliageEntries(); ++i)
	{
		const int32 BranchIndex = FoliageFacadeOutput.GetFoliageEntry(i).BranchId;
		TArray<int32>& IDs = BranchIndexToFoliageIDs.FindOrAdd(BranchIndex);
		IDs.Add(i);
	}
	for (const TPair<int32, TArray<int32>>& Pair : BranchIndexToFoliageIDs)
	{
		int32 BranchId = Pair.Key;
		const TArray<int32>& FoliageIDs = Pair.Value;
		FoliageFacadeOutput.SetFoliageIdsArray(BranchId, FoliageIDs);
	}
}
