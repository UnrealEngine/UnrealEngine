// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Utils/PVAttributes.h"
#include "GeometryCollection/ManagedArrayCollection.h"


struct FPVFloatRamp;


struct FPVGrafter
{
	struct FDistributionSettings
	{
		const float EthyleneThreshold;
		const float InstanceSpacing;
		const FPVFloatRamp* InstanceSpacingRamp;
		const float InstanceSpacingRampEffect;
		const int32 MaxPerBranch;
	};

	struct FScaleSettings
	{
		const float BaseScale;
		const float BranchScaleImpact;
		const float MinScale;
		const float MaxScale;
		const float RandomScaleMin;
		const float RandomScaleMax;
		const FPVFloatRamp* ScaleRamp;
	};

	struct FVectorSettings
	{
		const bool OverrideAxilAngle;
		const float AxilAngle;
		const FPVFloatRamp* AxilAngleRamp;
		const float AxilAngleRampUpperValue;
		const float AxilAngleRampEffect;
	};

	struct FMiscSettings
	{
		const int32 RandomSeed;
	};

	struct FPVGraftAttributes
	{
		int32 BranchIndex;
		int32 PointIndex;
		FVector3f AttachmentPoint;
		FVector3f UpVector;
		FVector3f NormalVector;
		float Scale;
		float LengthFromRoot;
		bool bIsTipInstance;
	};

	template <typename T>
	static TArray<T> LerpArrayElements(const TArray<T>& InArray1, const TArray<T>& InArray2, const float Alpha);

	static int32 AddPointToCollection(FManagedArrayCollection& OutCollection, const int32 CurrentPointIndex, const int32 NextPointIndex,
	                                  const float Alpha, const int32 BudNumber);

	static FTransform GetPointTransform(const FVector3f AttachmentPoint, const FVector3f UpVector, const FVector3f NormalVector,
	                                    const float Scale);

	static void RecomputeBranchChildren(
		PV::FBranchNumberAttributeConstView BranchNumberAttribute,
		PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
		PV::FBranchChildrenAttributeView BranchChildrenAttribute);

	static void ComputeBranchGradientAttribute(
		PV::FPointBranchGradientAttributeView PointBranchGradientAttribute,
		PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
		PV::FBranchChildrenAttributeConstView BranchChildrenAttribute,
		PV::FBranchNumberAttributeConstView BranchNumberAttribute,
		PV::FBranchPointsAttributeConstView BranchPointsAttribute);

	static void RescaleBranchForGraftingOnTip(FManagedArrayCollection& OutCollection, const int32 BranchIndex, const int32 BranchTipPointIndex,
	                                          const float GraftTrunkLength);

	template <typename Fn>
	static void ForEachGraftPointExcludingRoot(const int32 NumPoints, const int32 RootIndex, Fn&& Func);

	static void SetGraft(FManagedArrayCollection& OutCollection, const FManagedArrayCollection& SourceSkeletonCollection,
	                     const FManagedArrayCollection& SourceGraftCollection, const FPVGraftAttributes& InAttributes);

	static bool RemoveFoliageDataIfPresent(FManagedArrayCollection& OutCollection);

	static void DistributeGraft(FManagedArrayCollection& OutCollection, const FManagedArrayCollection& SourceSkeletonCollection,
	                            FManagedArrayCollection& SourceGraftCollection, const FDistributionSettings& DistributionSettings,
	                            const FScaleSettings& ScaleSettings, const FVectorSettings& VectorSettings, const FMiscSettings& MiscSettings);
};
