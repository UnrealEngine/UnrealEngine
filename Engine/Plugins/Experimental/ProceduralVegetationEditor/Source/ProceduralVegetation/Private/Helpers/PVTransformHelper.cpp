// Copyright Epic Games, Inc. All Rights Reserved.

#include "Helpers/PVTransformHelper.h"
#include "Helpers/PVAttributesHelper.h"

bool PV::Transform::RecursiveRotateBranchPoints_SplitPoints(
	const FRotateBranchPointsAttributeCollection& Attributes,
	int32 BranchIndex,
	const FRotateBranchPointsFunction& RotatePointsBody,
	const FVector3f& TrunkPivot
)
{
	using namespace PV::AttributesHelper;

	if (!Attributes.IsValid())
	{
		return false;
	}

	struct FPointState
	{
		int32     ParentPointIndex = INDEX_NONE;
		FVector3f ParentPivotPoint = FVector3f::ZeroVector;
		FVector3f ParentIdentityPosition = FVector3f::ZeroVector;
		FMatrix44f TransformMatrix = FMatrix44f::Identity;
	};
	RecursiveWalkBranchPoints_SplitPoints<FPointState, false>(
		Attributes.BranchChildren,
		Attributes.BranchParentNumber,
		Attributes.BranchNumber,
		Attributes.BranchPoints,
		Attributes.PointLengthFromRoot,
		BranchIndex,
		FPointState(),
		[&](int32 BranchIndex, int32 BranchPointIndex, int32 PointIndex, const TArray<int32>& ChildBranchIndices, FPointState& PointState)
		{
			const FRotateBranchPointParams Params = FRotateBranchPointParams(
				BranchIndex,
				BranchPointIndex,
				PointIndex,
				PointState.ParentPointIndex,
				ChildBranchIndices
			);
			FRotateBranchPointResult Result = {
				.Rotation = FQuat4f::Identity,
				.bAbsoluteRotation = false,
			};
			RotatePointsBody(Params, Result);

			const FVector3f& PointPosition = Attributes.PointPosition[PointIndex];
			const FVector3f RelativePosition = PointState.ParentPointIndex == INDEX_NONE
				? TrunkPivot
				: PointPosition - PointState.ParentIdentityPosition;

			const FMatrix44f LocalRotationMatrix = Result.Rotation.ToMatrix();
			const FMatrix44f LocalTranslationMatrix = FTranslationMatrix44f(RelativePosition);
			const FMatrix44f LocalTransformMatrix = LocalTranslationMatrix * LocalRotationMatrix;

			if (Result.bAbsoluteRotation)
			{
				const FMatrix44f TranslationOnly = FTranslationMatrix44f(PointState.TransformMatrix.GetOrigin() + LocalTransformMatrix.GetOrigin());
				PointState.TransformMatrix = LocalRotationMatrix * TranslationOnly;
			}
			else
			{
				PointState.TransformMatrix = LocalTransformMatrix * PointState.TransformMatrix;
			}

			PointState.ParentIdentityPosition = PointPosition;

			const FVector3f PointTranslation = PointState.TransformMatrix.GetOrigin() - PointPosition;
			const FQuat4f PointRotation = PointState.TransformMatrix.ToQuat();
			TransformPoint(Attributes, BranchIndex, PointIndex, PointTranslation, PointRotation);

			PointState.ParentPointIndex = PointIndex;

			return EForEachResult::Continue;
		}
	);

	return true;
}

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
		? PV::AttributesHelper::GetBranchPointFoliageEntryIds(
			Attributes.OptionalBranchPoints,
			Attributes.OptionalPointLengthFromRoot,
			Attributes.OptionalBranchFoliageIDs,
			Attributes.OptionalFoliageLengthFromRoot,
			BranchIndex,
			PointIndex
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
