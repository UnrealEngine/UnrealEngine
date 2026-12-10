// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Snapping/PolicySnapping.h"

#include "EditorInteractionEditorContext.h"
#include "ISnappingPolicy.h"
#include "SceneQueries/SceneSnappingManager.h"

namespace UE::Editor::Gizmos
{
	FGizmoPolicySnapper::FGizmoPolicySnapper(const TSharedPtr<ISnappingPolicy>& InSnappingPolicy)
		: SnappingPolicy(InSnappingPolicy)
	{
		TargetName = "Policy";
	}

	ESceneSnapQueryTargetResult FGizmoPolicySnapper::SnapPosition(const FVector& InPosition, FVector& OutSnappedPosition, const EAxisList::Type InAxisList) const
	{
		OutSnappedPosition = InPosition;

		IEditorInteractionEditorAccess* EditorAccess = IEditorInteractionEditorAccess::GetChecked();
		const FVector GridSize = FVector(EditorAccess->GetGridSize());
		SnappingPolicy->SnapPointToGrid(OutSnappedPosition, GridSize);

		return ESceneSnapQueryTargetResult::Snapped;
	}

	ESceneSnapQueryTargetResult FGizmoPolicySnapper::SnapPositionAxis(const double InAxisDelta, double& OutSnappedAxisDelta, const EAxisList::Type InAxis) const
	{
		if (InAxis == EAxisList::Screen)
		{
			return ESceneSnapQueryTargetResult::Unsupported;
		}

		const EAxis::Type Axis = EAxis::FromAxisList(InAxis); 

		FVector SnappedPosition;
		SnappedPosition.SetComponentForAxis(Axis, InAxisDelta);

		IEditorInteractionEditorAccess* EditorAccess = IEditorInteractionEditorAccess::GetChecked();
		const FVector GridSize = FVector(EditorAccess->GetGridSize());
		SnappingPolicy->SnapPointToGrid(SnappedPosition, GridSize);

		OutSnappedAxisDelta = SnappedPosition.GetComponentForAxis(Axis);

		return ESceneSnapQueryTargetResult::Snapped;
	}

	ESceneSnapQueryTargetResult FGizmoPolicySnapper::SnapRotation(const FQuat& InRotation, FQuat& OutRotation, const EAxisList::Type InAxisList) const
	{
		FRotator Rotation = InRotation.Rotator();
		SnappingPolicy->SnapRotatorToGrid(Rotation);

		OutRotation = Rotation.Quaternion();

		return ESceneSnapQueryTargetResult::Snapped;
	}

	ESceneSnapQueryTargetResult FGizmoPolicySnapper::SnapRotationAxisAngle(const double& InAngleDelta, double& OutSnappedAngleDelta, const EAxisList::Type InAxis) const
	{
		const EAxis::Type Axis = EAxis::FromAxisList(InAxis); 
		
		FRotator Rotation;
		Rotation.SetComponentForAxis(Axis, InAngleDelta);

		SnappingPolicy->SnapRotatorToGrid(Rotation);

		OutSnappedAngleDelta = Rotation.GetComponentForAxis(Axis);

		return ESceneSnapQueryTargetResult::Snapped;
	}

	ESceneSnapQueryTargetResult FGizmoPolicySnapper::SnapScale(const FVector& InScale, FVector& OutSnappedScale, const EAxisList::Type InAxisList) const
	{
		OutSnappedScale = InScale;

		IEditorInteractionEditorAccess* EditorAccess = IEditorInteractionEditorAccess::GetChecked();
		const FVector GridSize = FVector(EditorAccess->GetScaleGridSize());
		SnappingPolicy->SnapScale(OutSnappedScale, GridSize);

		return ESceneSnapQueryTargetResult::Snapped;
	}

	ESceneSnapQueryTargetResult FGizmoPolicySnapper::SnapScaleAxis(const double InAxisDelta, double& OutSnappedAxisDelta, const EAxisList::Type InAxis) const
	{
		if (InAxis == EAxisList::Screen)
		{
			return ESceneSnapQueryTargetResult::Unsupported;
		}

		const EAxis::Type Axis = EAxis::FromAxisList(InAxis); 
		
		FVector SnappedScale;
		SnappedScale.SetComponentForAxis(Axis, InAxisDelta);

		IEditorInteractionEditorAccess* EditorAccess = IEditorInteractionEditorAccess::GetChecked();
		const FVector GridSize = FVector(EditorAccess->GetScaleGridSize());
		SnappingPolicy->SnapScale(SnappedScale, GridSize);

		OutSnappedAxisDelta = SnappedScale.GetComponentForAxis(Axis);

		return ESceneSnapQueryTargetResult::Snapped;
	}

	bool FGizmoPolicySnapper::IsQueryTypeSupported(const ESceneSnapQueryType InQueryType) const
	{
		return true;
	}
}
