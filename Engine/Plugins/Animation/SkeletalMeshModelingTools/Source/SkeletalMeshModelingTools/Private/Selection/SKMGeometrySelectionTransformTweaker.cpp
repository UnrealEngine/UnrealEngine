// Copyright Epic Games, Inc. All Rights Reserved.

#include "Selection/SKMGeometrySelectionTransformTweaker.h"

#include "InteractiveToolsContext.h"
#include "ModelingSelectionInteraction.h"
#include "SkeletalMeshGizmoUtils.h"
#include "BaseGizmos/TransformProxy.h"
#include "EditorGizmos/EditorTransformGizmoUtil.h"
#include "EditorGizmos/TransformGizmo.h"
#include "Selection/GeometrySelectionManager.h"

#define LOCTEXT_NAMESPACE "USkeletalMeshGeometrySelectionTransformManipulator"

using namespace UE::Geometry;

void USkeletalMeshGeometrySelectionTransformTweaker::Setup(UGeometrySelectionManager* InSelectionManager)
{
	SelectionManager = InSelectionManager;

	SelectionManager->OnSelectionModified.AddUObject(this, &USkeletalMeshGeometrySelectionTransformTweaker::OnSelectionManager_SelectionModified);
}

void USkeletalMeshGeometrySelectionTransformTweaker::Shutdown()
{
	if (SelectionManager.IsValid())
	{
		SelectionManager->OnSelectionModified.RemoveAll(this);
	}
}

const FTransform& USkeletalMeshGeometrySelectionTransformTweaker::GetSelectionFrameTransform()
{
	return CachedSelectionFrameTransform;
}

void USkeletalMeshGeometrySelectionTransformTweaker::BeginTransformEdit()
{
	StartSelectionFrameTransform = CachedSelectionFrameTransform;
	Scale = FVector::One();
	// Sometimes when moving the 5.8 gizmo using indirect manipulation (ctrl left click)
	// BeginTransformEdit can be called twice in the same frame, coming from
	// UViewportClickDragBehavior::BeginCapture & UpdateCapture. To be investigated
	if (!SelectionManager->IsInActiveTransformation())
	{
		SelectionManager->BeginTransformation();
	}
}

void USkeletalMeshGeometrySelectionTransformTweaker::EndTransformEdit()
{
	SelectionManager->EndTransformation();
	
	UpdateSelectionFrameTransform();
}

bool USkeletalMeshGeometrySelectionTransformTweaker::IsEditingTransform() const
{
	return SelectionManager->IsInActiveTransformation();
}

void USkeletalMeshGeometrySelectionTransformTweaker::TweakTransform(FVector& InDrag, FRotator& InRot, FVector& InScale, bool bInIsWorldSpace)
{
	CachedSelectionFrameTransform.AddToTranslation(InDrag);
	CachedSelectionFrameTransform.SetRotation(InRot.Quaternion() * CachedSelectionFrameTransform.GetRotation());
	Scale += InScale;

	if (bInIsWorldSpace)
	{
		// For a world frame gizmo, the scaling needs to happen in world aligned gizmo space, but the 
		// rotation is still encoded in the local gizmo frame change.
		FQuat RotationToApply = CachedSelectionFrameTransform.GetRotation() * StartSelectionFrameTransform.GetRotation().Inverse();
		SelectionManager->UpdateTransformation([this, RotationToApply](int32 VertexID, const FVector3d& InitialPosition, const FTransform3d& WorldTransform)
			{
				FVector3d PosLocal = InitialPosition;
				FVector3d PosWorld = WorldTransform.TransformPosition(PosLocal);
				FVector3d PosWorldGizmo = PosWorld - StartSelectionFrameTransform.GetLocation();

				FVector3d NewPosWorld = RotationToApply * (Scale * PosWorldGizmo) + CachedSelectionFrameTransform.GetLocation();
				FVector3d NewPosLocal = WorldTransform.InverseTransformPosition(NewPosWorld);
				return NewPosLocal;
			});	
	}
	else
	{
		SelectionManager->UpdateTransformation([this](int32 VertexID, const FVector3d& InitialPosition, const FTransform3d& WorldTransform)
			{
				// For a local gizmo, we just get the coordinates in the original frame, scale in that frame,
				// then interpret them as coordinates in the new frame.
				FVector3d PosLocal = InitialPosition;
				FVector3d PosWorld = WorldTransform.TransformPosition(PosLocal);
				FVector3d PosGizmo = StartSelectionFrameTransform.InverseTransformPosition(PosWorld);
				PosGizmo = Scale * PosGizmo;
				FVector3d NewPosWorld = CachedSelectionFrameTransform.TransformPosition(PosGizmo);
				FVector3d NewPosLocal = WorldTransform.InverseTransformPosition(NewPosWorld);
				return NewPosLocal;
			});	
	}
	
}

void USkeletalMeshGeometrySelectionTransformTweaker::SetLocalFrameMode(EModelingSelectionInteraction_LocalFrameMode InLocalFrameMode)
{
	if (LocalFrameMode != InLocalFrameMode)
	{
		LocalFrameMode = InLocalFrameMode;
		UpdateSelectionFrameTransform();
	}
}

EModelingSelectionInteraction_LocalFrameMode USkeletalMeshGeometrySelectionTransformTweaker::GetLocalFrameMode() const
{
	return LocalFrameMode;
}

void USkeletalMeshGeometrySelectionTransformTweaker::OnSelectionManager_SelectionModified()
{
	UpdateSelectionFrameTransform();	
}

void USkeletalMeshGeometrySelectionTransformTweaker::UpdateSelectionFrameTransform()
{
	if (!SelectionManager->HasSelection())
	{
		return;
	}
	
	FFrame3d SelectionFrame;

	if (LocalFrameMode == EModelingSelectionInteraction_LocalFrameMode::FromGeometry)
	{
		SelectionManager->GetSelectionWorldFrame(SelectionFrame);
	}
	else
	{
		SelectionManager->GetTargetWorldFrame(SelectionFrame);
	}
	
	CachedSelectionFrameTransform = SelectionFrame.ToFTransform();
}

#undef LOCTEXT_NAMESPACE 

