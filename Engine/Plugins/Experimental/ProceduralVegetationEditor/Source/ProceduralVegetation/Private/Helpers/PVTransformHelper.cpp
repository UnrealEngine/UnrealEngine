// Copyright Epic Games, Inc. All Rights Reserved.

#include "Helpers/PVTransformHelper.h"

void PV::Transform::TransformPoint(
	const FTransformPointAttributeCollection& Attributes,
	int32 BranchIndex,
	int32 PointIndex,
	const FVector3f& Translation,
	const FQuat4f& Rotation
)
{
	if (!Attributes.IsValid())
	{
		return;
	}

	Attributes.PointPosition[PointIndex] += Translation;

	if (Attributes.OptionalBudDirection.IsValid())
	{
		PV::FBudDirectionView BudDirections = Attributes.OptionalBudDirection[PointIndex];
		BudDirections.Apical = Rotation.RotateVector(BudDirections.Apical);
		BudDirections.Axillary = Rotation.RotateVector(BudDirections.Axillary);
		BudDirections.GuideCurve = Rotation.RotateVector(BudDirections.GuideCurve);
		BudDirections.UpVector = Rotation.RotateVector(BudDirections.UpVector);
	}

	const bool bUpdateFoliateRotation = Attributes.OptionalBranchPoints.IsValid()
		&& Attributes.OptionalPointLengthFromRoot.IsValid()
		&& Attributes.OptionalBranchFoliageIDs.IsValid()
		&& Attributes.OptionalFoliageLengthFromRoot.IsValid();

	const TArray<int32> BranchSegmentFoliageEntryIds = bUpdateFoliateRotation
		? PV::PlantTraversalHelper::GetBranchPointFoliageEntryIds(
			Attributes.OptionalBranchPoints,
			Attributes.OptionalPointLengthFromRoot,
			Attributes.OptionalBranchFoliageIDs,
			Attributes.OptionalFoliageLengthFromRoot,
			BranchIndex,
			Attributes.OptionalBranchPoints[BranchIndex].Find(PointIndex)
		)
		: TArray<int32>();

	for (int32 FoliageEntryId : BranchSegmentFoliageEntryIds)
	{
		if (Attributes.OptionalFoliagePivotPoint.IsValid())
		{
			Attributes.OptionalFoliagePivotPoint[FoliageEntryId] += Translation;
		}

		if (Attributes.OptionalFoliageUpVector.IsValid())
		{
			Attributes.OptionalFoliageUpVector[FoliageEntryId] = Rotation.RotateVector(Attributes.OptionalFoliageUpVector[FoliageEntryId]);
		}

		if (Attributes.OptionalFoliageNormalVector.IsValid())
		{
			Attributes.OptionalFoliageNormalVector[FoliageEntryId] = Rotation.RotateVector(Attributes.OptionalFoliageNormalVector[FoliageEntryId]);
		}
	}
}
