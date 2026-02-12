// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVSlope.h"
#include "Helpers/PVTransformHelper.h"
#include "Helpers/PVAttributesHelper.h"

namespace PVSlope
{
	FQuat4f CalculateBranchRotation(float SlopeDirection, float SlopeAngle)
	{
		const float SlopeDirectionInRadians = FMath::DegreesToRadians(SlopeDirection);
		const float SlopeAngleInRadians = FMath::DegreesToRadians(SlopeAngle);

		const FQuat4f YawRotation = FQuat4f(FVector3f::UpVector, SlopeDirectionInRadians);
		const FQuat4f LeanRotation = FQuat4f(FVector3f::RightVector, SlopeAngleInRadians);
		return YawRotation * LeanRotation;
	}

	float CalculateTreeHeight(
		PV::FBranchChildrenAttributeConstView BranchChildrenAttribute,
		PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
		PV::FBranchNumberAttributeConstView BranchNumberAttribute,
		PV::FBranchPointsAttributeConstView BranchPointsAttribute,
		PV::FPointPositionAttributeConstView PointPositionAttribute,
		PV::FPointLengthFromRootAttributeConstView PointLengthFromRootAttribute,
		int32 TrunkIndex)
	{
		using namespace PV::AttributesHelper;

		const TArray<int32>& CurrentBranchPoints = BranchPointsAttribute[TrunkIndex];
		if (CurrentBranchPoints.Num() == 0)
		{
			return 0;
		}

		const FVector3f& RootPosition = PointPositionAttribute[CurrentBranchPoints[0]];

		float BranchLengthSquared = 0;
		RecursiveWalkBranchPoints_SplitPoints(
			BranchChildrenAttribute,
			BranchParentNumberAttribute,
			BranchNumberAttribute,
			BranchPointsAttribute,
			PointLengthFromRootAttribute,
			TrunkIndex,
			[&](int32 BranchIndex, int32 BranchPointIndex, int32 PointIndex, const TArray<int32>& ChildPointIndices)->EForEachResult
			{
				const FVector3f& PointPosition = PointPositionAttribute[PointIndex];
				const float PointDistSquared = (PointPosition - RootPosition).SizeSquared();
				if (PointDistSquared > BranchLengthSquared)
				{
					BranchLengthSquared = PointDistSquared;
				}
				return EForEachResult::Continue;
			}
		);

		return BranchLengthSquared > 0 ? FMath::Sqrt(BranchLengthSquared) : 0.f;
	}
}

void FPVSlope::ApplySlope(const FPVSlopeParams& InSlopeParams, FManagedArrayCollection& OutCollection)
{
	using namespace PV::Transform;

	const FRotateBranchPointsAttributeCollection Attributes(OutCollection);
	if (!Attributes.IsValid())
	{
		return;
	}

	for (const int32 TrunkIndex : PV::AttributesHelper::GetTrunkIndices(Attributes.BranchParentNumber))
	{
		const TArray<int32>& CurrentBranchPoints = Attributes.BranchPoints[TrunkIndex];
		if (CurrentBranchPoints.Num() == 0)
		{
			continue;
		}

		const float TreeHeight = PVSlope::CalculateTreeHeight(
			Attributes.BranchChildren,
			Attributes.BranchParentNumber,
			Attributes.BranchNumber,
			Attributes.BranchPoints,
			Attributes.PointPosition,
			Attributes.PointLengthFromRoot,
			TrunkIndex
		);
		const FVector3f TrunkPosition = Attributes.PointPosition[CurrentBranchPoints[0]];
		const FVector3f TrunkPivot = InSlopeParams.TrunkPivotPoint == EPVSlopeTrunkPivotPoint::Origin ? FVector3f::ZeroVector : TrunkPosition;
		const FRotateBranchPointsFunction CalcRotationFunction = [&](const FRotateBranchPointParams& Params, FRotateBranchPointResult& Result)
		{
			const FVector3f Position = Attributes.PointPosition[Params.PointIndex];
			const float TreeAngleAlpha = 1.0 - (TreeHeight > 0 ? ((Position - TrunkPosition).Size() / TreeHeight) : 0);
			const float AngleStrength = FMath::Clamp(FMath::Pow(TreeAngleAlpha, InSlopeParams.BendStrength), 0.0, 1.0);

			Result.Rotation = PVSlope::CalculateBranchRotation(InSlopeParams.SlopeDirection, InSlopeParams.SlopeAngle * AngleStrength);
			Result.bAbsoluteRotation = true;
		};

		RecursiveRotateBranchPoints_SplitPoints(Attributes, TrunkIndex, CalcRotationFunction, TrunkPivot);
	}
}
