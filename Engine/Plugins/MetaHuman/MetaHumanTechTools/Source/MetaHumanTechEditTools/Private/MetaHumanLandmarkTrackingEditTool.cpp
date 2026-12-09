// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetaHumanLandmarkTrackingEditTool.h"

#include "Components/PrimitiveComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Kismet/KismetRenderingLibrary.h"
#include "MHTechLandmarkTracker.h"
#include "MHTechTrackingObservationUtils.h"
#include "Misc/App.h"
#include "RHI.h"
#include "ScopedTransaction.h"
#include "TextureResource.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MetaHumanLandmarkTrackingEditTool)

#define LOCTEXT_NAMESPACE "MetaHumanLandmarkTrackingEditTool"

void UMetaHumanLandmarkTrackingEditTool::Initialize(FName InToolName, const FMHTechLandmarkTrackingState& InitialState)
{
	check(IsInGameThread());
	Shutdown();
	ToolName = InToolName;
	State = InitialState;
	SetFlags(RF_Transactional);
	Tracker = NewObject<UMHTechLandmarkTracker>(this, NAME_None, RF_Transient);
	Tracker->Initialize(NewObject<UMHTechTrackerModels>(Tracker, NAME_None, RF_Transient));
	bInitialized = true;
	Status = FText::GetEmpty();
}

void UMetaHumanLandmarkTrackingEditTool::ReleaseCapture()
{
	if (Capture)
	{
		Capture->ClearShowOnlyComponents();
		Capture->DestroyComponent();
		Capture = nullptr;
	}
}

void UMetaHumanLandmarkTrackingEditTool::DetachTarget()
{
	++ContextRevision;
	ActiveTarget = {};
	CurveController.Reset();
	CommittedCurves.Reset();
	Texture = nullptr;
	ReleaseCapture();
	OnPresentationChanged.Broadcast();
}

void UMetaHumanLandmarkTrackingEditTool::Shutdown()
{
	bInitialized = false;
	DetachTarget();
	if (Tracker)
	{
		Tracker->CancelLoadTrackers();
	}
	Tracker = nullptr;
	OnPresentationChanged.Clear();
	OnChanged.Clear();
	OnCommitted.Clear();
	Super::Shutdown();
}

void UMetaHumanLandmarkTrackingEditTool::LoadTrackers()
{
	if (bInitialized && Tracker)
	{
		Tracker->LoadTrackers();
	}
}

bool UMetaHumanLandmarkTrackingEditTool::CanTrack() const
{
	return bInitialized && !bTracking && ActiveTarget.IsValid() && Tracker && Tracker->IsReady() && FApp::CanEverRender() && !GUsingNullRHI;
}

FText UMetaHumanLandmarkTrackingEditTool::GetStatus() const
{
	if (!bInitialized)
	{
		return LOCTEXT("Detached", "Landmark tracking is not available.");
	}
	if (bTracking)
	{
		return LOCTEXT("Tracking", "Tracking landmarks...");
	}
	return Tracker && !Tracker->IsReady()
		? LOCTEXT("Loading", "Face trackers are loading or unavailable. Verify MetaHuman Tracking Content and the NNE runtime are installed.")
		: Status;
}

void UMetaHumanLandmarkTrackingEditTool::SetTarget(const FMHTechTrackingTargetKey& Key, const FTransform& Transform)
{
	if (!bInitialized || (Key == ActiveTarget && Transform.Equals(ActiveTransform)))
	{
		return;
	}
	++ContextRevision;
	ReleaseCapture();
	ActiveTarget = Key;
	ActiveTransform = Transform;
	Status = FText::GetEmpty();
	RebuildPresentation();
}

const FMHTechTrackingObservation* UMetaHumanLandmarkTrackingEditTool::GetObservation() const
{
	return bInitialized && ActiveTarget.IsValid() ? State.PerTarget.Find(ActiveTarget) : nullptr;
}

bool UMetaHumanLandmarkTrackingEditTool::GetConstraintSnapshot(FMHTechLandmarkConstraints& OutConstraints) const
{
	OutConstraints = {};
	const FMHTechTrackingObservation* Observation = GetObservation();
	if (!Observation || !Observation->IsValid() || CommittedCurves.IsEmpty())
	{
		return false;
	}
	OutConstraints.Target = ActiveTarget;
	OutConstraints.Camera = Observation->Camera;
	OutConstraints.CaptureTransform = Observation->CaptureTransform;
	OutConstraints.ImageSize = Observation->ImageSize;
	OutConstraints.Curves = CommittedCurves;
	return true;
}

void UMetaHumanLandmarkTrackingEditTool::RebuildPresentation()
{
	CurveController.Reset();
	CommittedCurves.Reset();
	Texture = nullptr;
	const FMHTechTrackingObservation* Observation = GetObservation();
	if (Observation && Tracker)
	{
		if (!Observation->IsValid())
		{
			Status = LOCTEXT("InvalidObservation", "Stored tracking observation is invalid. Track the target again.");
		}
		else
		{
			Tracker->InitializeContourData(Observation->ImageSize.X, Observation->ImageSize.Y);
			TSharedPtr<FMHTechCurveController> Controller = Tracker->GetCurveDataController();
			if (UE::MetaHuman::LandmarkTracking::LoadController(*Observation, *Controller))
			{
				Controller->GenerateCurvesFromControlVertices();
				Controller->GenerateDrawDataForDensePoints();
				CurveController = Controller;
				// Cache the committed visible contours. A live, uncommitted drag must not change solver input.
				FMHTechTrackingObservation DisplayObservation;
				UE::MetaHuman::LandmarkTracking::UpdateVisibleCurves(DisplayObservation, *Controller);
				CommittedCurves = MoveTemp(DisplayObservation.Curves);
				if (FApp::CanEverRender() && !GUsingNullRHI)
				{
					Texture = UTexture2D::CreateTransient(Observation->ImageSize.X, Observation->ImageSize.Y, PF_B8G8R8A8);
					if (Texture && Texture->GetPlatformData() && !Texture->GetPlatformData()->Mips.IsEmpty())
					{
						FByteBulkData& Bulk = Texture->GetPlatformData()->Mips[0].BulkData;
						FColor* Pixels = static_cast<FColor*>(Bulk.Lock(LOCK_READ_WRITE));
						// Scene capture alpha is not opacity (the capture leaves it 0) and tracking reads only color.
						// Slate alpha-blends the viewer brush, so display the capture opaque. The stored observation is unchanged.
						for (int32 Index = 0; Index < Observation->ImagePixels.Num(); ++Index)
						{
							Pixels[Index] = Observation->ImagePixels[Index];
							Pixels[Index].A = 255;
						}
						Bulk.Unlock();
						Texture->UpdateResource();
					}
				}
			}
			else
			{
				Status = LOCTEXT("InvalidControls", "Stored curve controls could not be restored. Track the target again.");
			}
		}
	}
	OnPresentationChanged.Broadcast();
}

void UMetaHumanLandmarkTrackingEditTool::SetState(const FMHTechLandmarkTrackingState& InState)
{
	State = InState;
	ReconcileAfterUndo();
}

void UMetaHumanLandmarkTrackingEditTool::ReconcileAfterUndo()
{
	// Transactions can outlive the editor session. Never recreate resources after Shutdown.
	if (!bInitialized)
	{
		return;
	}
	++ContextRevision;
	Status = FText::GetEmpty();
	RebuildPresentation();
	NotifyChanged();
}

bool UMetaHumanLandmarkTrackingEditTool::CommitObservation(const FMHTechTrackingTargetKey& Key, const FMHTechTrackingObservation* Observation)
{
	check(IsInGameThread());
	if (!bInitialized || bSuppressCommit || !Key.IsValid() || (Observation && !Observation->IsValid()))
	{
		return false;
	}
	const FMHTechTrackingObservation* Previous = State.PerTarget.Find(Key);
	if ((!Previous && !Observation) || (Previous && Observation && *Previous == *Observation))
	{
		return false;
	}
	// Copy before mutating the map: callers may have supplied an entry from GetState().
	TOptional<FMHTechTrackingObservation> Updated;
	if (Observation)
	{
		Updated = *Observation;
	}
	FScopedTransaction Transaction(LOCTEXT("EditTracking", "Edit Landmark Tracking"));
	Modify();
	if (Updated)
	{
		State.PerTarget.Add(Key, MoveTemp(*Updated));
	}
	else
	{
		State.PerTarget.Remove(Key);
	}
	++ContextRevision;
	if (Key == ActiveTarget)
	{
		Status = FText::GetEmpty();
		RebuildPresentation();
	}
	NotifyCommitted();
	return true;
}

void UMetaHumanLandmarkTrackingEditTool::CommitCurveEdits()
{
	const FMHTechTrackingObservation* Current = GetObservation();
	if (!Current || !CurveController || bSuppressCommit)
	{
		return;
	}
	FMHTechTrackingObservation Updated = *Current;
	UE::MetaHuman::LandmarkTracking::SaveController(Updated, *CurveController);
	// Selection and derived draw caches are not authored edits.
	if (Updated.Curves.OrderIndependentCompareEqual(Current->Curves) && Updated.ControlVertices.OrderIndependentCompareEqual(Current->ControlVertices))
	{
		return;
	}
	CommitObservation(ActiveTarget, &Updated);
}

void UMetaHumanLandmarkTrackingEditTool::ClearObservation()
{
	CommitObservation(ActiveTarget, nullptr);
}

bool UMetaHumanLandmarkTrackingEditTool::CaptureAndTrack(const FMHTechLandmarkCaptureRequest& Request)
{
	check(IsInGameThread());
	if (!CanTrack() || Request.Target != ActiveTarget || !Request.TargetTransform.Equals(ActiveTransform) || !Request.World.IsValid()
		|| Request.Components.IsEmpty() || Request.ImageSize.X <= 0 || Request.ImageSize.Y <= 0 || Request.ImageSize.X > 4096 || Request.ImageSize.Y > 4096
		|| Request.TargetTransform.ContainsNaN() || Request.Camera.Location.ContainsNaN() || Request.Camera.Rotation.ContainsNaN()
		|| !FMath::IsFinite(Request.Camera.FOV) || Request.Camera.FOV <= 0 || Request.Camera.FOV >= 180
		|| Request.Camera.OffCenterProjectionOffset.ContainsNaN() || !FMath::IsFinite(Request.Camera.PerspectiveNearClipPlane)
		|| (Request.Camera.ProjectionMode != ECameraProjectionMode::Perspective && Request.Camera.ProjectionMode != ECameraProjectionMode::Orthographic)
		|| (Request.Camera.ProjectionMode == ECameraProjectionMode::Orthographic
			&& (!FMath::IsFinite(Request.Camera.OrthoWidth) || Request.Camera.OrthoWidth <= 0 || !FMath::IsFinite(Request.Camera.OrthoNearClipPlane)
				|| !FMath::IsFinite(Request.Camera.OrthoFarClipPlane) || Request.Camera.OrthoFarClipPlane <= Request.Camera.OrthoNearClipPlane)))
	{
		Status = LOCTEXT("InvalidCapture", "The target or capture camera is unavailable.");
		return false;
	}
	for (const TWeakObjectPtr<UPrimitiveComponent>& Component : Request.Components)
	{
		if (!Component.IsValid() || Component->GetWorld() != Request.World.Get() || !Component->IsRegistered())
		{
			return false;
		}
	}
	TGuardValue<bool> TrackingGuard(bTracking, true);
	const uint64 Revision = ContextRevision;
	ReleaseCapture();
	Capture = NewObject<USceneCaptureComponent2D>(this, NAME_None, RF_Transient);
	Capture->bCaptureEveryFrame = false;
	Capture->bCaptureOnMovement = false;
	Capture->bAlwaysPersistRenderingState = true;
	Capture->CaptureSource = SCS_FinalToneCurveHDR;
	Capture->PrimitiveRenderMode = ESceneCapturePrimitiveRenderMode::PRM_UseShowOnlyList;
	Capture->TextureTarget = NewObject<UTextureRenderTarget2D>(Capture, NAME_None, RF_Transient);
	Capture->TextureTarget->InitAutoFormat(Request.ImageSize.X, Request.ImageSize.Y);
	Capture->TextureTarget->UpdateResourceImmediate(false);
	Capture->RegisterComponentWithWorld(Request.World.Get());
	for (const TWeakObjectPtr<UPrimitiveComponent>& Component : Request.Components)
	{
		Capture->ShowOnlyComponent(Component.Get());
	}
	FMHTechTrackingObservation Observation;
	Observation.ImageSize = Request.ImageSize;
	Observation.CaptureTransform = Request.TargetTransform;
	Observation.Camera = Request.Camera;
	Observation.Camera.AspectRatio = float(Request.ImageSize.X) / Request.ImageSize.Y;
	Capture->SetWorldLocationAndRotation(Observation.Camera.Location, Observation.Camera.Rotation);
	Capture->ProjectionType = Observation.Camera.ProjectionMode;
	Capture->OrthoWidth = Observation.Camera.OrthoWidth;
	Capture->FOVAngle = Observation.Camera.FOV;
	Capture->bUseCustomProjectionMatrix = true;
	Capture->CustomProjectionMatrix = Observation.Camera.CalculateProjectionMatrix();
	Capture->CaptureScene();
	const bool bCaptured = UKismetRenderingLibrary::ReadRenderTarget(Capture, Capture->TextureTarget, Observation.ImagePixels);
	ReleaseCapture();
	if (!bCaptured)
	{
		Status = LOCTEXT("CaptureFailed", "Could not capture the target. The previous observation is preserved.");
		return false;
	}
	const FFrameTrackingContourData Result = Tracker->TrackImage(Observation.ImagePixels, Request.ImageSize.X, Request.ImageSize.Y);
	if (!bInitialized || Revision != ContextRevision || Request.Target != ActiveTarget)
	{
		return false;
	}
	if (!Result.ContainsData())
	{
		Status = LOCTEXT("TrackFailed", "No face was tracked. Face the camera toward the head and try again.");
		return false;
	}
	Tracker->InitializeContourData(Request.ImageSize.X, Request.ImageSize.Y);
	Tracker->GetTrackingContours(Result);
	UE::MetaHuman::LandmarkTracking::SaveController(Observation, *Tracker->GetCurveDataController());
	if (Observation.Curves.IsEmpty() || !Observation.IsValid())
	{
		RebuildPresentation();
		Status = LOCTEXT("InvalidTrackedObservation", "Tracked contours could not be initialized. The previous observation is preserved.");
		return false;
	}
	const bool bCommitted = CommitObservation(Request.Target, &Observation);
	Status = LOCTEXT("Tracked", "Face tracked. Drag curve points to refine the observation.");
	return bCommitted;
}

#undef LOCTEXT_NAMESPACE
