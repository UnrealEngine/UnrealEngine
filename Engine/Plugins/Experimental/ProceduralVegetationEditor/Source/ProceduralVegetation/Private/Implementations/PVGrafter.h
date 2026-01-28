// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GeometryCollection/ManagedArrayCollection.h"

// #include "PVGrafter.generated.h"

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
	};

	static FTransform GetPointTransform(const FVector3f AttachmentPoint, const FVector3f UpVector, const FVector3f NormalVector,
	                                    const float Scale);

	static void SetGraft(FManagedArrayCollection& OutCollection, const FManagedArrayCollection& SourceSkeletonCollection,
	                     const FManagedArrayCollection& SourceGraftCollection, const FPVGraftAttributes& InAttributes,
	                     const TMap<int32, int32>& FoliageNamesOldIDsToNewIDs);
	
	static TMap<int32, int32> SetFoliageNames(FManagedArrayCollection& OutCollection, const FManagedArrayCollection& SourceGraftCollection);
	
	static void DistributeGraft(FManagedArrayCollection& OutCollection, const FManagedArrayCollection& SourceSkeletonCollection,
	                            const FManagedArrayCollection& SourceGraftCollection, const FDistributionSettings& DistributionSettings,
	                            const FScaleSettings& ScaleSettings, const FVectorSettings& VectorSettings, const FMiscSettings& MiscSettings);
};
