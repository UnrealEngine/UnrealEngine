// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Utils/PVAttributes.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Helpers/PVPhyllotaxyHelper.h"

struct FPVFoliageDistributionConditions;
struct FPVFloatRamp;

struct FPVGrafter
{
	struct FHormoneBasedSettings
	{
		struct FDistributionSettings
		{
			const float EthyleneThreshold;
			const float InstanceSpacing;
			const FPVFloatRamp* InstanceSpacingRamp;
			const float InstanceSpacingRampEffect;
			const int32 MaxPerBranch;
		};
		
		struct FPhyllotaxySettings
		{
			const bool ResetPhyllotaxy;
			const EPhyllotaxyType PhyllotaxyType;
			const EPhyllotaxyFormation PhyllotaxyFormation;
			const int32 MinimumNodeBuds;
			const int32 MaximumNodeBuds;
			const float PhyllotaxyAdditionalAngle;
			const float PhyllotaxyOffset;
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
	};

	struct FParametricSettings
	{
		enum class EDistributionBasis : uint8
		{
			Plant,
			Branch
		};

		struct FSpacingSettings
		{
			const int32 BranchDensity;
			const float RelativeStart;
			const float RelativeEnd;
			const bool LimitStartGeneration;
			const int32 StartGeneration;
			const bool LimitEndGeneration;
			const int32 EndGeneration;
			const EDistributionBasis SpacingBasis;
			const FPVFloatRamp* SpacingRamp;
		};

		struct FAngleSettings
		{
			const float Rotation;
			const float AxilAngle;
			const float RandomizeAxilAngleMinimum;
			const float RandomizeAxilAngleMaximum;
			const EDistributionBasis AxilAngleRampBasis;
			const FPVFloatRamp* AxilAngleRamp;
		};

		struct FScaleSettings
		{
			const EDistributionBasis ScaleRampBasis;
			const float BaseScale;
			const float RandomizeScaleAngleMinimum;
			const float RandomizeScaleAngleMaximum;
			const FPVFloatRamp* ScaleRamp;
		};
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

	static FTransform GetPointTransform(const FVector3f AttachmentPoint, const FVector3f UpVector, const FVector3f NormalVector,
	                                    const float Scale);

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
	
	static TArray<FManagedArrayCollection> ExtractIndividualPlants(const FManagedArrayCollection& InCollection);

	static void DistributeGraftWithHormoneBasedSettings(FManagedArrayCollection& OutCollection,
	                                                    const FManagedArrayCollection& SourceSkeletonCollection,
	                                                    TArray<FManagedArrayCollection>& SourceGraftCollections,
	                                                    const FHormoneBasedSettings::FDistributionSettings& DistributionSettings,
	                                                    const FHormoneBasedSettings::FPhyllotaxySettings& PhyllotaxySettings,
	                                                    const FHormoneBasedSettings::FScaleSettings& ScaleSettings,
	                                                    const FHormoneBasedSettings::FVectorSettings& VectorSettings,
	                                                    const FMiscSettings& MiscSettings,
	                                                    const FPVFoliageDistributionConditions& DistributionConditions);

	static TMap<int32, float> ComputeBranchLengths(
		PV::FPointLengthFromRootAttributeConstView PointLengthFromRootAttribute,
		PV::FBranchPointsAttributeConstView BranchPointsAttribute);

	static FVector3f SampleVectorByFloat(
		const float SampleValue,
		const TArray<int32>& SortedPointIndices,
		PV::FPointPlantGradientAttributeConstView PointPlantGradientAttribute,
		PV::FPointPositionAttributeConstView PointPositionAttribute);

	static float SampleFloatByFloat(
		const float SampleValue,
		const TArray<int32>& SortedPointIndices,
		PV::FPointPlantGradientAttributeConstView PointPlantGradientAttribute,
		PV::FPointLengthFromRootAttributeConstView PointLengthFromRootAttribute);

	static bool FindPointByNormalizedLengthFromRoot(
		float SampleValue,
		const TArray<int32>& SortedPointIndices,
		PV::FPointLengthFromRootAttributeConstView PointLengthFromRootAttribute,
		const float LFRofRoot,
		const float LFRofTip,
		int32& PreviousPointIndex,
		int32& NextPointIndex,
		float& OutAlpha);

	static void ComputeRotationAnglesForGraft(
		const FVector3f& ApicalDirection,
		const FVector3f& BudDirectionUp,
		const float AxilAngle,
		const float TwistAroundApical,
		FVector3f& OutUpDirection,
		FVector3f& OutNormalDirection);

	static void DistributeGraftWithParametricSettings(FManagedArrayCollection& OutCollection,
	                                                  const FManagedArrayCollection& SourceSkeletonCollection,
	                                                  TArray<FManagedArrayCollection>& SourceGraftCollections,
	                                                  const FParametricSettings::FSpacingSettings& SpacingSettings,
	                                                  const FParametricSettings::FAngleSettings& AngleSettings,
	                                                  const FParametricSettings::FScaleSettings& ScaleSettings,
	                                                  const FMiscSettings& MiscSettings,
	                                                  const FPVFoliageDistributionConditions& DistributionConditions);
};
