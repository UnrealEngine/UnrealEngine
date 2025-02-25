// Copyright Epic Games, Inc. All Rights Reserved.

#include "Snapping/PolicySnapping.h"

#include "Editor.h"
#include "ISnappingPolicy.h"
#include "SceneQueries/SceneSnappingManager.h"

namespace UE::Editor::Gizmos
{
	FGizmoPolicySnapper::FGizmoPolicySnapper(const TSharedPtr<ISnappingPolicy>& InSnappingPolicy)
		: SnappingPolicy(InSnappingPolicy)
	{
		TargetName = "Policy";
	}

	ESceneSnapQueryTargetResult FGizmoPolicySnapper::SnapTransform(const FTransform& InTransform, FVector& OutSnappedTransform) const
	{
		return FSceneSnapQueryTargetHandler::SnapTransform(InTransform, OutSnappedTransform);
	}

	ESceneSnapQueryTargetResult FGizmoPolicySnapper::SnapPosition(const FVector& InPosition, FVector& OutSnappedPosition, const EAxisList::Type InAxisList) const
	{
		OutSnappedPosition = InPosition;
		const FVector GridSize = FVector(GEditor->GetGridSize());
		SnappingPolicy->SnapPointToGrid(OutSnappedPosition, GridSize);

		return ESceneSnapQueryTargetResult::Snapped;
	}

	ESceneSnapQueryTargetResult FGizmoPolicySnapper::SnapPositionAxis(const double InAxisDelta, double& OutSnappedAxisDelta, const EAxis::Type InAxis) const
	{
		FVector SnappedPosition;
		SnappedPosition.SetComponentForAxis(InAxis, InAxisDelta);

		const FVector GridSize = FVector(GEditor->GetGridSize());
		SnappingPolicy->SnapPointToGrid(SnappedPosition, GridSize);

		OutSnappedAxisDelta = SnappedPosition.GetComponentForAxis(InAxis);

		return ESceneSnapQueryTargetResult::Snapped;
	}

	ESceneSnapQueryTargetResult FGizmoPolicySnapper::SnapRotation(const FQuat& InRotation, FQuat& OutRotation, const EAxisList::Type InAxisList) const
	{
		FRotator Rotation = InRotation.Rotator();
		SnappingPolicy->SnapRotatorToGrid(Rotation);

		OutRotation = Rotation.Quaternion();

		return ESceneSnapQueryTargetResult::Snapped;
	}

	ESceneSnapQueryTargetResult FGizmoPolicySnapper::SnapRotationAxisAngle(const double& InAngleDelta, double& OutSnappedAngleDelta, const EAxis::Type InAxis) const
	{
		FRotator Rotation;
		Rotation.SetComponentForAxis(InAxis, InAngleDelta);

		SnappingPolicy->SnapRotatorToGrid(Rotation);

		OutSnappedAngleDelta = Rotation.GetComponentForAxis(InAxis);

		return ESceneSnapQueryTargetResult::Snapped;
	}

	ESceneSnapQueryTargetResult FGizmoPolicySnapper::SnapScale(const FVector& InScale, FVector& OutSnappedScale, const EAxisList::Type InAxisList) const
	{
		OutSnappedScale = InScale;
		const FVector GridSize = FVector(GEditor->GetScaleGridSize());
		SnappingPolicy->SnapScale(OutSnappedScale, GridSize);

		return ESceneSnapQueryTargetResult::Snapped;
	}

	ESceneSnapQueryTargetResult FGizmoPolicySnapper::SnapScaleAxis(const double InAxisDelta, double& OutSnappedAxisDelta, const EAxis::Type InAxis) const
	{
		FVector SnappedScale;
		SnappedScale.SetComponentForAxis(InAxis, InAxisDelta);

		const FVector GridSize = FVector(GEditor->GetScaleGridSize());
		SnappingPolicy->SnapScale(SnappedScale, GridSize);

		OutSnappedAxisDelta = SnappedScale.GetComponentForAxis(InAxis);

		return ESceneSnapQueryTargetResult::Snapped;
	}

	bool FGizmoPolicySnapper::IsQueryTypeSupported(const ESceneSnapQueryType InQueryType) const
	{
		return true;
	}
}
