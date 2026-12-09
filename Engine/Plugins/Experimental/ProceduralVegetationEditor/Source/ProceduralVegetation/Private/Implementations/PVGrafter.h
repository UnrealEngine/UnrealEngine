// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Utils/PVAttributes.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Helpers/PVHormoneDistributionHelper.h"
#include "Helpers/PVParametricDistributionHelper.h"

using namespace PV::ParametricDistributionHelper;
using namespace PV::HormoneDistributionHelper;

struct FPVDistributionConditionParams;
struct FPVFloatRamp;

// Threads imported-mesh geometry through graft distribution so each instance's geometry folds into one merged
// payload, bud numbers remapped to the grafted skeleton, for the Mesh Builder to deform.
struct FPVGraftGeometryMergeContext
{
	// Index-aligned 1:1 with the SourceGraftCollections passed to DistributeGraftWith*Settings. Null entry = no geometry.
	const TArray<const FManagedArrayCollection*>* SourceGeometries = nullptr;
	// Seeds the merge verbatim. Null = host has no imported geometry.
	const FManagedArrayCollection* HostGeometry = nullptr;
	// Filled only when the host or at least one graft contributed geometry.
	FManagedArrayCollection* OutMergedGeometry = nullptr;
	bool bMerged = false;
};

struct FPVGrafter
{
	struct FPVGraftAttributes
	{
		int32 BranchIndex;
		int32 PointIndex;
		int32 CurrentBudNumber;
		FVector3f AttachmentPoint;
		FVector3f UpVector;
		FVector3f NormalVector;
		float Scale;
		float LengthFromRoot;
		bool bIsTipInstance;
	};

	static FTransform GetPointTransform(const FVector3f AttachmentPoint, const FVector3f UpVector, const FVector3f NormalVector,
	                                    const float Scale);

	static void RescaleBranchForGraftingOnTip(FManagedArrayCollection& OutCollection, const int32 BranchIndex, const int32 BranchTipPointIndex,
	                                          const float GraftTrunkLength);

	template <typename Fn>
	static void ForEachGraftPointExcludingRoot(const int32 NumPoints, const int32 RootIndex, Fn&& Func);

	// OutBudRemap (optional): filled with the source-graft old-BudNumber -> new-BudNumber mapping used when
	// renumbering the grafted points, so callers can re-key the instance's imported geometry bind data to match.
	static void SetGraft(FManagedArrayCollection& OutCollection,
	                     const FManagedArrayCollection& SourceGraftCollection, const FPVGraftAttributes& InAttributes,
	                     TMap<int32, int32>* OutBudRemap = nullptr);

	static bool RemoveFoliageDataIfPresent(FManagedArrayCollection& OutCollection);

	static TArray<FManagedArrayCollection> ExtractIndividualPlants(const FManagedArrayCollection& InCollection);

	static void DistributeGraftWithHormoneBasedSettings(
		FManagedArrayCollection& OutCollection,
		TArray<FManagedArrayCollection>& SourceGraftCollections,
		const FHormoneSettings::FDistributionSettings& DistributionSettings,
		const FHormoneSettings::FPhyllotaxySettings& PhyllotaxySettings,
		const FHormoneSettings::FScaleSettings& ScaleSettings,
		const FHormoneSettings::FAxilSettings& AxilSettings,
		const FPVDistributionVectorParams& VectorSettings,
		const FPVDistributionConditionParams& DistributionConditions,
		const int32 RandomSeed,
		const bool bRecomputeLightDetected,
		FPVGraftGeometryMergeContext* InOutGeometryContext = nullptr);

	static void DistributeGraftWithParametricSettings(
		FManagedArrayCollection& OutCollection,
		TArray<FManagedArrayCollection>& SourceGraftCollections,
		const FParametricSettings::FSpacingSettings& SpacingSettings,
		const FParametricSettings::FPhyllotaxySettings& PhyllotaxySettings,
		const FParametricSettings::FAngleSettings& AngleSettings,
		const FParametricSettings::FScaleSettings& ScaleSettings,
		const FPVDistributionVectorParams& VectorSettings,
		const FPVDistributionConditionParams& DistributionConditions,
		const int32 RandomSeed,
		const bool bRecomputeLightDetected,
		FPVGraftGeometryMergeContext* InOutGeometryContext = nullptr);
};
