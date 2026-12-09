// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/MetaHumanCustomMeshContourMechanic.h"

#include "Kismet/GameplayStatics.h"
#include "MetaHumanLandmarkTrackingEditTool.h"
#include "SceneManagement.h"
#include "ToolContextInterfaces.h"
#include "Tools/MetaHumanConformFromCustomMeshInteractiveTool.h"
#include "Tools/MetaHumanConformTargetScene.h"

void UMetaHumanCustomMeshContourMechanic::Setup(UInteractiveTool* InTool)
{
	Super::Setup(InTool);

	Tool = CastChecked<UMetaHumanConformFromCustomMeshInteractiveTool>(InTool);
	TrackingTool = Tool->GetLandmarkTrackingEditTool();
	if (TrackingTool)
	{
		TrackingTool->OnPresentationChanged.AddUObject(this, &ThisClass::PresentationChanged);
		TrackingTool->LoadTrackers();
	}

	Tool->OnTargetChanging.AddUObject(this, &ThisClass::ClearPresentation);
	Tool->OnTargetChanged.AddUObject(this, &ThisClass::Restore);
	Tool->OnTargetPlacementChanged.AddUObject(this, &ThisClass::Restore);
}

void UMetaHumanCustomMeshContourMechanic::PresentationChanged()
{
	OnPresentationChanged.Broadcast();
}

void UMetaHumanCustomMeshContourMechanic::ClearPresentation()
{
	if (TrackingTool)
	{
		TrackingTool->DetachTarget();
	}
}

void UMetaHumanCustomMeshContourMechanic::Shutdown()
{
	ClearPresentation();

	if (TrackingTool)
	{
		TrackingTool->OnPresentationChanged.RemoveAll(this);
	}

	if (Tool)
	{
		Tool->OnTargetChanging.RemoveAll(this);
		Tool->OnTargetChanged.RemoveAll(this);
		Tool->OnTargetPlacementChanged.RemoveAll(this);
	}

	OnPresentationChanged.Clear();
	TrackingTool = nullptr;
	Tool = nullptr;

	Super::Shutdown();
}

void UMetaHumanCustomMeshContourMechanic::Restore()
{
	if (!TrackingTool || !Tool)
	{
		return;
	}

	Status = FText::GetEmpty();
	if (Tool->HasReadyTarget())
	{
		TrackingTool->SetTarget(Tool->GetActiveTargetKey(), Tool->GetTargetScene()->GetMeshTransform());
	}
	else
	{
		TrackingTool->DetachTarget();
	}
}

bool UMetaHumanCustomMeshContourMechanic::CanTrack() const
{
	return Tool && Tool->HasReadyTarget() && TrackingTool && TrackingTool->CanTrack();
}

bool UMetaHumanCustomMeshContourMechanic::HasObservation() const
{
	return TrackingTool && TrackingTool->GetObservation();
}

FText UMetaHumanCustomMeshContourMechanic::GetTrackingStatus() const
{
	if (!Status.IsEmpty())
	{
		return Status;
	}

	return TrackingTool ? TrackingTool->GetStatus() : NSLOCTEXT("MetaHumanTracking", "NoTool", "Landmark tracking is not available in this editor.");
}

TSharedPtr<FMHTechCurveController> UMetaHumanCustomMeshContourMechanic::GetCurveDataController() const
{
	return TrackingTool ? TrackingTool->GetCurveController() : nullptr;
}

UTexture2D* UMetaHumanCustomMeshContourMechanic::GetTrackingTexture() const
{
	return TrackingTool ? TrackingTool->GetTexture() : nullptr;
}

FIntPoint UMetaHumanCustomMeshContourMechanic::GetTrackingImageSize() const
{
	const FMHTechTrackingObservation* Observation = TrackingTool ? TrackingTool->GetObservation() : nullptr;
	return Observation ? Observation->ImageSize : FIntPoint::ZeroValue;
}

void UMetaHumanCustomMeshContourMechanic::OnCurvesEdited()
{
	if (TrackingTool)
	{
		TrackingTool->CommitCurveEdits();
	}
}

void UMetaHumanCustomMeshContourMechanic::ClearObservation()
{
	if (TrackingTool)
	{
		TrackingTool->ClearObservation();
	}
}

bool UMetaHumanCustomMeshContourMechanic::Track(bool bAutoFrame)
{
	Status = FText::GetEmpty();
	FMHTechLandmarkCaptureRequest Request;
	return CanTrack() && Tool->BuildLandmarkCaptureRequest(bAutoFrame, Request, Status) && TrackingTool->CaptureAndTrack(Request);
}

void UMetaHumanCustomMeshContourMechanic::Render(IToolsContextRenderAPI* API)
{
	FMHTechLandmarkConstraints Snapshot;
	const FMHTechLandmarkConstraints* Current = TrackingTool && TrackingTool->GetConstraintSnapshot(Snapshot) ? &Snapshot : nullptr;
	if (!bShowCurves || !Current || !Tool || !Tool->HasReadyTarget() || !API)
	{
		return;
	}

	const UMetaHumanConformTargetScene* TargetScene = Tool->GetTargetScene();
	if (!TargetScene || !Current->CaptureTransform.Equals(TargetScene->GetMeshTransform()))
	{
		return;
	}

	const FViewCameraState CameraState = API->GetCameraState();
	const bool bCapturedOrthographic = Current->Camera.ProjectionMode == ECameraProjectionMode::Orthographic;

	// These are image-space observations, so only overlay them on the captured view.
	if (!Current->Camera.Location.Equals(CameraState.Position) || !Current->Camera.Rotation.Quaternion().Equals(CameraState.Orientation)
		|| bCapturedOrthographic != CameraState.bIsOrthographic
		|| (bCapturedOrthographic ? !FMath::IsNearlyEqual(Current->Camera.OrthoWidth, CameraState.OrthoWorldCoordinateWidth)
								  : !FMath::IsNearlyEqual(Current->Camera.FOV, CameraState.HorizontalFOVDegrees)))
	{
		return;
	}

	FPrimitiveDrawInterface* PDI = API->GetPrimitiveDrawInterface();
	if (!PDI)
	{
		return;
	}

	FMatrix View;
	FMatrix Projection;
	FMatrix ViewProjection;
	UGameplayStatics::GetViewProjectionMatrix(Current->Camera, View, Projection, ViewProjection);
	const FMatrix Inverse = ViewProjection.Inverse();
	const FVector ViewDirection = Current->Camera.Rotation.Vector();
	const FPlane DrawingPlane(Current->Camera.Location + ViewDirection * 10.0, ViewDirection);

	for (const TPair<FString, FMHTechCurvePoints>& Curve : Current->Curves)
	{
		TOptional<FVector> Previous;
		for (const FVector2D& Point : Curve.Value.Points)
		{
			const double X = Point.X / Current->ImageSize.X * 2 - 1;
			const double Y = 1 - Point.Y / Current->ImageSize.Y * 2;
			const FVector4 Start = Inverse.TransformFVector4(FVector4(X, Y, 1, 1));
			const FVector4 End = Inverse.TransformFVector4(FVector4(X, Y, 0.01, 1));
			if (FMath::IsNearlyZero(Start.W) || FMath::IsNearlyZero(End.W))
			{
				Previous.Reset();
				continue;
			}

			const FVector Origin(Start.X / Start.W, Start.Y / Start.W, Start.Z / Start.W);
			const FVector Far(End.X / End.W, End.Y / End.W, End.Z / End.W);
			const FVector Direction = (Far - Origin).GetSafeNormal();
			if (FMath::IsNearlyZero(FVector::DotProduct(Direction, ViewDirection)))
			{
				Previous.Reset();
				continue;
			}

			const FVector Position = FMath::RayPlaneIntersection(Origin, Direction, DrawingPlane);
			if (Position.ContainsNaN())
			{
				Previous.Reset();
				continue;
			}

			// Match the reference mechanic's thin overlay; no mesh hit or surface offset is needed.
			if (Previous)
			{
				PDI->DrawLine(*Previous, Position, CurveColor, SDPG_Foreground, /*Thickness=*/0.0f);
			}

			Previous = Position;
		}
	}
}
