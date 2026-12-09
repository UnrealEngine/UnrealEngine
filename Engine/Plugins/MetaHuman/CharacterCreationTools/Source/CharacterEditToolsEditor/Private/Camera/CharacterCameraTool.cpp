// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Camera/CharacterCameraTool.h"

// Core
#include "Math/Box.h"
#include "Math/BoxSphereBounds.h"

// CharacterEditTools
#include "CharacterEditToolsLog.h"
#include "Tools/Camera/CharacterCameraConfig.h"
#include "Tools/Camera/ICharacterCameraViewportController.h"
#include "Tools/Camera/ICharacterCameraFocusTargetProvider.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterCameraTool)

#define LOCTEXT_NAMESPACE "CharacterCameraTool"

namespace UE::CharacterEdit::CameraDefaults
{
	/** Half-extent of the focus box used to frame a single picked point (FocusOnSelectedPoint). */
	constexpr double SelectedPointFocusHalfExtent = 5.0;
}

void UCharacterCameraTool::Initialize(const FInitParams& InParams)
{
	// Camera framing is transient session state owned by the tool: start each session at the config's default frame,
	// with Auto Frame on for hosts that opt in.
	ToolName = InParams.ToolName;
	Config = InParams.Config;
	ActiveFrameName = Config->DefaultFrame;
	bAutoFrameAvailable = InParams.bStartInAutoFrame;
	bAutoFrameEnabled = InParams.bStartInAutoFrame;
}

void UCharacterCameraTool::SetViewportController(ICharacterCameraViewportController* InController)
{
	ViewportController = InController;

	// Defer the initial framing to the first settled tick (see Tick): FocusOnBox fits the focus box to the
	// viewport's size/aspect, which isn't valid until the viewport is realized. Framing now (during editor
	// setup) would leave the camera at the wrong distance.
	bHasAppliedInitialFraming = false;
}

void UCharacterCameraTool::SetFocusTargetProvider(TScriptInterface<ICharacterCameraFocusTargetProvider> InProvider)
{
	FocusTargetProvider = MoveTemp(InProvider);

	// Re-arm the deferred initial framing so the next settled tick reframes now that geometry is available.
	bHasAppliedInitialFraming = false;
}

void UCharacterCameraTool::FocusOnFrame(FName InFrameName, bool bRotate, bool bInstant)
{
	if (ActiveFrameName != InFrameName)
	{
		// Camera state is transient session state the asset editor doesn't track, so this opens no transaction
		// and isn't undoable.
		ActiveFrameName = InFrameName;

		UE_LOGF(LogCharacterEditTools, Display, "Camera tool: framing '%ls'", *InFrameName.ToString());

		// Notify observers (e.g. the toolbar widget). Nothing to persist - the state lives only on the tool.
		NotifyChanged();
	}

	ApplyFrameToViewport(InFrameName, bRotate, bInstant);
}

void UCharacterCameraTool::CycleFrame()
{
	if (!Config || Config->Frames.IsEmpty())
	{
		return;
	}

	// Advance to the next frame in config order (wrapping); start from the first if the active frame isn't found.
	const int32 CurrentIndex = Config->Frames.IndexOfByPredicate(
		[this](const FCharacterCameraFrame& Frame) { return Frame.Name == ActiveFrameName; });

	const int32 NextIndex = Config->Frames.IsValidIndex(CurrentIndex)
		? (CurrentIndex + 1) % Config->Frames.Num()
		: 0;

	FocusOnFrame(Config->Frames[NextIndex].Name, /*bRotate*/ true, /*bInstant*/ false);
}

FName UCharacterCameraTool::GetActiveFrameName() const
{
	return ActiveFrameName;
}

const UCharacterCameraConfig* UCharacterCameraTool::GetConfig() const
{
	return Config;
}

bool UCharacterCameraTool::IsAutoFrameAvailable() const
{
	return bAutoFrameAvailable;
}

bool UCharacterCameraTool::IsAutoFrameEnabled() const
{
	return bAutoFrameAvailable && bAutoFrameEnabled;
}

void UCharacterCameraTool::SetAutoFrameEnabled(bool bEnable)
{
	if (!bAutoFrameAvailable || bAutoFrameEnabled == bEnable)
	{
		return;
	}

	bAutoFrameEnabled = bEnable;
	NotifyChanged();

	// Turning it on catches up with the frame the host last asked for.
	if (bAutoFrameEnabled && !AutoFrameTarget.IsNone() && AutoFrameTarget != ActiveFrameName)
	{
		FocusOnFrame(AutoFrameTarget, /*bRotate*/ false, /*bInstant*/ false);
	}
}

void UCharacterCameraTool::RequestAutoFrame(FName InFrameName)
{
	if (!bAutoFrameAvailable || !Config)
	{
		return;
	}

	// Frame names come from the (overridable) config: ignore a request this config doesn't define rather than
	// falling back to its default frame.
	if (!Config->FindFrameByName(InFrameName))
	{
		UE_LOGF(LogCharacterEditTools, Verbose, "Camera tool: Auto Frame request '%ls' is not a frame in the camera config; ignored.", *InFrameName.ToString());
		return;
	}

	AutoFrameTarget = InFrameName;

	// Only a change of frame moves the camera, so manual navigation is kept until the request changes.
	if (bAutoFrameEnabled && InFrameName != ActiveFrameName)
	{
		FocusOnFrame(InFrameName, /*bRotate*/ false, /*bInstant*/ false);
	}
}

void UCharacterCameraTool::SetSelectedPoint(const FVector& InPoint)
{
	SelectedPointFocusTarget = InPoint;
}

void UCharacterCameraTool::FocusOnSelectedPoint(bool bInstant)
{
	if (!ViewportController || !SelectedPointFocusTarget.IsSet())
	{
		return;
	}

	// A picked point is a runtime concept, not a config frame: frame it directly without touching the state.
	ViewportController->SetOrbitCamera(true);

	const FVector Point = SelectedPointFocusTarget.GetValue();
	const FBox PointBox{
		Point - UE::CharacterEdit::CameraDefaults::SelectedPointFocusHalfExtent,
		Point + UE::CharacterEdit::CameraDefaults::SelectedPointFocusHalfExtent };
	ViewportController->FocusOnBox(PointBox, bInstant);
}

void UCharacterCameraTool::SetFOV(float InFOV)
{
	if (ViewportController)
	{
		ViewportController->SetCameraFOV(InFOV);
	}

	// FOV is transient (not persisted): notify observers so the toolbar widget refreshes, but do not commit.
	CachedFOV = InFOV;
	NotifyChanged();
}

float UCharacterCameraTool::GetFOV() const
{
	return CachedFOV;
}

void UCharacterCameraTool::SetNearClipPlane(float InNearPlane)
{
	if (ViewportController)
	{
		ViewportController->SetNearClipPlane(InNearPlane);
		NotifyChanged();
	}
}

float UCharacterCameraTool::GetNearClipPlane() const
{
	return ViewportController ? ViewportController->GetNearClipPlane() : 0.0f;
}

void UCharacterCameraTool::SetFarClipPlane(float InFarPlane)
{
	if (ViewportController)
	{
		ViewportController->SetFarClipPlane(InFarPlane);
		NotifyChanged();
	}
}

float UCharacterCameraTool::GetFarClipPlaneOverride() const
{
	return ViewportController ? ViewportController->GetFarClipPlaneOverride() : 0.0f;
}

void UCharacterCameraTool::SetUseDistanceScaledCameraSpeed(bool bEnable)
{
	if (ViewportController)
	{
		ViewportController->SetUseDistanceScaledCameraSpeed(bEnable);
		NotifyChanged();
	}
}

bool UCharacterCameraTool::IsUsingDistanceScaledCameraSpeed() const
{
	return ViewportController && ViewportController->IsUsingDistanceScaledCameraSpeed();
}

void UCharacterCameraTool::ResetCameraDefaults()
{
	if (ViewportController)
	{
		ViewportController->ResetCameraToDefaults();
		CachedFOV = ViewportController->GetCameraViewState().FOV;
		NotifyChanged();
	}
}

void UCharacterCameraTool::ReconcileAfterUndo()
{
	// Camera state is transient and the tool is non-transactional, so this is not expected to run; reconcile the
	// viewport to the current framing anyway to satisfy the base contract.
	ReconcileViewportToState();
}

void UCharacterCameraTool::ReconcileViewportToState()
{
	// Re-apply the current framing to the viewport (attach / initial-framing paths).
	ApplyFrameToViewport(ActiveFrameName, /*bRotate*/ true, /*bInstant*/ true);
}

void UCharacterCameraTool::ApplyFrameToViewport(FName InFrameName, bool bRotate, bool bInstant)
{
	if (!ViewportController || !Config)
	{
		return;
	}

	// Resolve the frame; fall back to the config's default frame when the name is unset/unknown so an
	// unconfigured selection still frames something.
	const FCharacterCameraFrame* Frame = Config->FindFrameByName(InFrameName);
	if (!Frame)
	{
		Frame = Config->FindFrameByName(Config->DefaultFrame);
	}
	if (!Frame)
	{
		return;
	}

	// Framing is an orbit operation (matches the reference viewport client).
	ViewportController->SetOrbitCamera(true);

	if (bRotate)
	{
		ViewportController->SetViewRotation(Frame->Rotation);
	}

	// Resolve this frame's geometry from the provider, keyed by the frame's focus target (falling back to the
	// config's fallback target if the provider doesn't recognize it).
	FCharacterCameraFocusBounds FocusBounds;
	if (!ResolveFocusBounds(Frame->FocusTarget, FocusBounds))
	{
		return;
	}

	FBoxSphereBounds Bounds(FocusBounds.Origin, FocusBounds.BoxExtent, FocusBounds.SphereRadius);

	// Apply the frame's offset (fraction of extent) then its distance scale (mirrors FocusOnFace/Body).
	Bounds.Origin += Bounds.BoxExtent * Frame->Offset;
	Bounds = FBoxSphereBounds(Bounds.Origin, Bounds.BoxExtent * Frame->DistanceScale, Bounds.SphereRadius * Frame->DistanceScale);

	ViewportController->FocusOnBox(Bounds.GetBox(), bInstant);
}

bool UCharacterCameraTool::ResolveFocusBounds(FName InFocusTarget, FCharacterCameraFocusBounds& OutBounds) const
{
	// Call through Execute_ so a Blueprint implementer (which has no C++ vtable entry for the interface) is
	// dispatched correctly.
	if (!FocusTargetProvider.GetObject())
	{
		return false;
	}

	if (ICharacterCameraFocusTargetProvider::Execute_GetCameraFocusBounds(FocusTargetProvider.GetObject(), InFocusTarget, OutBounds))
	{
		return true;
	}

	// The provider doesn't support the requested target. Fall back to the config's fallback target so framing
	// still works, and log the substitution so a misconfigured frame is easy to spot.
	const FName Fallback = Config ? Config->FallbackFocusTarget : FName();
	if (!Fallback.IsNone() && Fallback != InFocusTarget)
	{
		UE_LOGF(LogCharacterEditTools, Warning,
			"Camera tool: focus target '%ls' not supported by the provider; falling back to '%ls'.",
			*InFocusTarget.ToString(), *Fallback.ToString());

		if (ICharacterCameraFocusTargetProvider::Execute_GetCameraFocusBounds(FocusTargetProvider.GetObject(), Fallback, OutBounds))
		{
			return true;
		}
	}

	UE_LOGF(LogCharacterEditTools, Warning,
		"Camera tool: could not resolve focus bounds for target '%ls' (no usable fallback).",
		*InFocusTarget.ToString());
	return false;
}

void UCharacterCameraTool::Tick(float DeltaTime)
{
	// IsTickable() guarantees the controller is set, but guard defensively.
	if (!ViewportController)
	{
		return;
	}

	const ICharacterCameraViewportController::FCameraViewState CameraState = ViewportController->GetCameraViewState();
	if (!CameraState.bIsSettled)
	{
		return;
	}

	// Apply the initial framing once the viewport is settled (has a valid size). Doing this here, rather than at
	// attach time, mirrors the reference viewport client: FocusOnBox needs the viewport's size/aspect to place
	// the camera at the right distance.
	if (!bHasAppliedInitialFraming)
	{
		bHasAppliedInitialFraming = true;
		ReconcileViewportToState();
	}

	// Live-sync: the user still drives the camera directly on the client, so mirror the observed FOV and
	// notify observers (the toolbar widget) when it changes. Frame changes flow through the tool already.
	if (!bHasSyncedCameraState || CachedFOV != CameraState.FOV)
	{
		CachedFOV = CameraState.FOV;
		bHasSyncedCameraState = true;
		NotifyChanged();
	}
}

ETickableTickType UCharacterCameraTool::GetTickableTickType() const
{
	// Conditional so IsTickable() gates per-frame; the CDO never ticks.
	return HasAnyFlags(RF_ClassDefaultObject) ? ETickableTickType::Never : ETickableTickType::Conditional;
}

bool UCharacterCameraTool::IsTickable() const
{
	// Only tick while attached to a controller to pull live state from.
	return ViewportController != nullptr;
}

TStatId UCharacterCameraTool::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UCharacterCameraTool, STATGROUP_Tickables);
}

#undef LOCTEXT_NAMESPACE
