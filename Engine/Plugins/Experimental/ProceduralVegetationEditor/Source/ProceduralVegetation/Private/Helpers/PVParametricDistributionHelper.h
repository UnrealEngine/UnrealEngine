// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "PVFoliageHelper.h"
#include "Utils/PVAttributes.h"
#include "Utils/PVFloatRamp.h"

using namespace PV::DistributionConditionUtils;

namespace PV::ParametricDistributionHelper
{
	namespace FParametricSettings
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

	struct FAttachmentPoint
	{
		int32 BranchIndex;
		int32 PointIndexA;
		int32 PointIndexB;
		float PointAlpha;
		FVector3f Position;
		FVector3f UpDirection;
		FVector3f NormalDirection;

		float Scale;
		float LengthFromRoot;
		bool bIsTipInstance;
		int32 TipPointIndex;

		ConditionPicker::FPointConditionSample ConditionSample;
	};

	void ComputeAttachmentPoints(
		FManagedArrayCollection& OutCollection,
		const FNormalizedPointCaches& NormalizedPointCaches,
		const FParametricSettings::FSpacingSettings& SpacingSettings,
		const FParametricSettings::FAngleSettings& AngleSettings,
		const FParametricSettings::FScaleSettings& ScaleSettings,
		FRandomStream& RandomStream,
		TArray<FAttachmentPoint>& OutAttachmentPoints);

	TMap<int32, float> ComputeBranchLengths(
		FPointLengthFromRootAttributeConstView PointLengthFromRootAttribute,
		FBranchPointsAttributeConstView BranchPointsAttribute);

	FVector3f SampleVectorByFloat(
		const float SampleValue,
		const TArray<int32>& SortedPointIndices,
		FPointPlantGradientAttributeConstView PointPlantGradientAttribute,
		FPointPositionAttributeConstView PointPositionAttribute);

	float SampleFloatByFloat(
		const float SampleValue,
		const TArray<int32>& SortedPointIndices,
		FPointPlantGradientAttributeConstView PointPlantGradientAttribute,
		FPointLengthFromRootAttributeConstView PointLengthFromRootAttribute);

	bool FindPointByNormalizedLengthFromRoot(
		float SampleValue,
		const TArray<int32>& SortedPointIndices,
		FPointLengthFromRootAttributeConstView PointLengthFromRootAttribute,
		const float LFRofRoot,
		const float LFRofTip,
		int32& PreviousPointIndex,
		int32& NextPointIndex,
		float& OutAlpha);

	void ComputeRotationAnglesForAttachment(
		const FVector3f& ApicalDirection,
		const FVector3f& BudDirectionUp,
		const float AxilAngle,
		const float TwistAroundApical,
		FVector3f& OutUpDirection,
		FVector3f& OutNormalDirection);
}
