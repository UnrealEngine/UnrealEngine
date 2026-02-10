// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVSlope.h"
#include "Helpers/PVAttributesHelper.h"
#include "Facades/PVAttributes.h"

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

	float CalcBranchLength(
		PV::FBranchChildrenAttributeConstView BranchChildrenAttribute,
		PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
		PV::FBranchNumberAttributeConstView BranchNumberAttribute,
		PV::FBranchPointsAttributeConstView BranchPointsAttribute,
		PV::FPointPositionAttributeConstView PointPositionAttribute,
		int32 BranchIndex)
	{
		const TArray<int32>& CurrentBranchPoints = BranchPointsAttribute[BranchIndex];
		if (CurrentBranchPoints.Num() == 0)
		{
			return 0;
		}

		const FVector3f& RootPosition = PointPositionAttribute[CurrentBranchPoints[0]];

		float BranchLengthSquared = 0;
		PV::AttributesHelper::RecursiveWalkBranchPoints_FusedPoints(
			BranchChildrenAttribute,
			BranchParentNumberAttribute,
			BranchNumberAttribute,
			BranchPointsAttribute,
			BranchIndex,
			[&](int32 BranchIndex, int32 BranchPointIndex, int32 PointIndex, const TArray<int32>& ChildPointIndices)->PV::AttributesHelper::EForEachResult
			{
				const FVector3f& PointPosition = PointPositionAttribute[PointIndex];
				const float PointDistSquared = (PointPosition - RootPosition).SizeSquared();
				if (PointDistSquared > BranchLengthSquared)
				{
					BranchLengthSquared = PointDistSquared;
				}
				return PV::AttributesHelper::EForEachResult::Continue;
			}
		);

		return BranchLengthSquared > 0 ? FMath::Sqrt(BranchLengthSquared) : 0.f;
	}

	struct FApplySlopeAttributes
	{
		PV::FPointPositionAttributeView PointPosition;
		PV::FBudDirectionAttributeView BudDirection;
		PV::FPointLengthFromRootAttributeView PointLengthFromRoot;
		PV::FFoliagePivotPointAttributeView FoliagePivotPoint;
		PV::FFoliageUpVectorAttributeView FoliageUpVector;
		PV::FFoliageNormalVectorAttributeView FoliageNormalVector;
		PV::FFoliageLengthFromRootAttributeConstView FoliageLengthFromRoot;
		PV::FBranchChildrenAttributeConstView BranchChildren;
		PV::FBranchParentNumberAttributeConstView BranchParentNumber;
		PV::FBranchNumberAttributeConstView BranchNumber;
		PV::FBranchPointsAttributeConstView BranchPoints;
		PV::FBranchFoliageIDsAttributeConstView BranchFoliageIDs;
	};

	void ApplySlope_Recursive(
		const FApplySlopeAttributes& Attributes,
		const int32 BranchIndex,
		const FPVSlopeParams& SlopeParams,
		float TreeHeight,
		const FVector3f& TrunkPosition,
		FVector3f ParentPosition,
		FVector3f ParentIdentityPosition
	)
	{
		const TArray<int32>& CurrentBranchPoints = Attributes.BranchPoints[BranchIndex];

		for (int32 Index = 0; Index < CurrentBranchPoints.Num(); ++Index)
		{
			const int32 PointIndex = CurrentBranchPoints[Index];
			const int32 PrevPointIndex = Index > 0 ? CurrentBranchPoints[Index - 1] : INDEX_NONE;
			FVector3f& Position = Attributes.PointPosition[PointIndex];

			const float TreeAngleAlpha = 1.0 - (TreeHeight > 0 ? ((Position - TrunkPosition).Size() / TreeHeight) : 0);
			const float AngleStrength = FMath::Clamp(FMath::Pow(TreeAngleAlpha, SlopeParams.BendStrength), 0.0, 1.0);

			const FQuat4f SlopeRotation = CalculateBranchRotation(SlopeParams.SlopeDirection, SlopeParams.SlopeAngle * AngleStrength);

			PV::FBudDirectionView BudDirections = Attributes.BudDirection[PointIndex];
			BudDirections.Apical = SlopeRotation.RotateVector(BudDirections.Apical);
			BudDirections.Axillary = SlopeRotation.RotateVector(BudDirections.Axillary);
			BudDirections.GuideCurve = SlopeRotation.RotateVector(BudDirections.GuideCurve);
			BudDirections.UpVector = SlopeRotation.RotateVector(BudDirections.UpVector);

			const TArray<int32> BranchSegmentFoliageEntryIds = PV::AttributesHelper::GetBranchPointFoliageEntryIds(
				Attributes.BranchPoints, 
				Attributes.PointLengthFromRoot,
				Attributes.BranchFoliageIDs, 
				Attributes.FoliageLengthFromRoot,
				BranchIndex, 
				PointIndex
			);

			for (int32 FoliageEntryId : BranchSegmentFoliageEntryIds)
			{
				const FVector3f& FoliageEntryPivotPoint = Attributes.FoliagePivotPoint[FoliageEntryId];
				const FVector3f NewFoliageEntryPivotPoint = SlopeRotation.RotateVector(FoliageEntryPivotPoint - ParentIdentityPosition) + ParentPosition;
				Attributes.FoliagePivotPoint[FoliageEntryId] = NewFoliageEntryPivotPoint;

				const FVector3f FoliageEntryUpVector = Attributes.FoliageUpVector[FoliageEntryId];
				const FVector3f NewFoliageEntryUpVector = SlopeRotation.RotateVector(FoliageEntryUpVector);
				Attributes.FoliageUpVector[FoliageEntryId] = NewFoliageEntryUpVector;

				const FVector3f FoliageEntryNormalVector = Attributes.FoliageNormalVector[FoliageEntryId];
				const FVector3f NewFoliageEntryNormalVector = SlopeRotation.RotateVector(FoliageEntryNormalVector);
				Attributes.FoliageNormalVector[FoliageEntryId] = NewFoliageEntryNormalVector;
			}

			const FVector3f NewPosition = SlopeRotation.RotateVector(Position - ParentIdentityPosition) + ParentPosition;

			ParentIdentityPosition = Position;
			Position = NewPosition;
			ParentPosition = Position;

			const TArray<int32> BranchSegmentChildren = PV::AttributesHelper::GetBranchPointChildBranchIndices_SplitPoints(
				Attributes.BranchChildren,
				Attributes.BranchParentNumber,
				Attributes.BranchNumber,
				Attributes.BranchPoints,
				Attributes.PointLengthFromRoot,
				BranchIndex, 
				PointIndex
			);

			for (const int32 ChildIndex : BranchSegmentChildren)
			{
				ApplySlope_Recursive(
					Attributes,
					ChildIndex,
					SlopeParams,
					TreeHeight,
					TrunkPosition,
					ParentPosition,
					ParentIdentityPosition
				);
			}
		}
	}
}

void FPVSlope::ApplySlope(const FPVSlopeParams& InSlopeParams, FManagedArrayCollection& OutCollection)
{
	const PV::FBranchChildrenAttributeConstView BranchChildrenAttribute = PV::FBranchChildrenAttribute::FindAttribute(OutCollection);
	const PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute = PV::FBranchParentNumberAttribute::FindAttribute(OutCollection);
	const PV::FBranchNumberAttributeConstView BranchNumberAttribute = PV::FBranchNumberAttribute::FindAttribute(OutCollection);
	const PV::FBranchPointsAttributeConstView BranchPointsAttribute = PV::FBranchPointsAttribute::FindAttribute(OutCollection);
	const PV::FBranchFoliageIDsAttributeConstView BranchFoliageIDsAttribute = PV::FBranchFoliageIDsAttribute::FindAttribute(OutCollection);
	const PV::FFoliageLengthFromRootAttributeConstView FoliageLengthFromRootAttribute = PV::FFoliageLengthFromRootAttribute::FindAttribute(OutCollection);

	PV::FPointPositionAttributeView PointPositionAttribute = PV::FPointPositionAttribute::FindAttribute(OutCollection);
	PV::FBudDirectionAttributeView BudDirectionAttribute = PV::FBudDirectionAttribute::FindAttribute(OutCollection);
	PV::FPointLengthFromRootAttributeView PointLengthFromRootAttribute = PV::FPointLengthFromRootAttribute::FindAttribute(OutCollection);
	PV::FFoliagePivotPointAttributeView FoliagePivotPointAttribute = PV::FFoliagePivotPointAttribute::FindAttribute(OutCollection);
	PV::FFoliageUpVectorAttributeView FoliageUpVectorAttribute = PV::FFoliageUpVectorAttribute::FindAttribute(OutCollection);
	PV::FFoliageNormalVectorAttributeView FoliageNormalVectorAttribute = PV::FFoliageNormalVectorAttribute::FindAttribute(OutCollection);

	if (!BranchChildrenAttribute
	 || !BranchParentNumberAttribute
	 || !BranchNumberAttribute
	 || !BranchPointsAttribute
	 || !BranchFoliageIDsAttribute
	 || !PointPositionAttribute
	 || !BudDirectionAttribute
	 || !PointLengthFromRootAttribute
	 || !FoliagePivotPointAttribute
	 || !FoliageUpVectorAttribute
	 || !FoliageNormalVectorAttribute
	 || !FoliageLengthFromRootAttribute)
	{
		return;
	}

	const PVSlope::FApplySlopeAttributes Attributes = {
		PointPositionAttribute,
		BudDirectionAttribute,
		PointLengthFromRootAttribute,
		FoliagePivotPointAttribute,
		FoliageUpVectorAttribute,
		FoliageNormalVectorAttribute,
		FoliageLengthFromRootAttribute,
		BranchChildrenAttribute,
		BranchParentNumberAttribute,
		BranchNumberAttribute,
		BranchPointsAttribute,
		BranchFoliageIDsAttribute
	};

	for (const int32 TrunkIndex : PV::AttributesHelper::GetTrunkIndices(BranchParentNumberAttribute))
	{
		const TArray<int32>& CurrentBranchPoints = BranchPointsAttribute[TrunkIndex];
		if (CurrentBranchPoints.Num() == 0)
		{
			continue;
		}

		const float BranchLength = PVSlope::CalcBranchLength(
			BranchChildrenAttribute,
			BranchParentNumberAttribute,
			BranchNumberAttribute,
			BranchPointsAttribute,
			PointPositionAttribute,
			TrunkIndex
		);
		const FVector3f TrunkPosition = PointPositionAttribute[CurrentBranchPoints[0]];
		const FVector3f PivotPoint = InSlopeParams.TrunkPivotPoint == EPVSlopeTrunkPivotPoint::Origin ? FVector3f::ZeroVector : TrunkPosition;

		PVSlope::ApplySlope_Recursive(
			Attributes,
			TrunkIndex,
			InSlopeParams,
			BranchLength,
			TrunkPosition,
			PivotPoint,
			PivotPoint
		);
	}
}
