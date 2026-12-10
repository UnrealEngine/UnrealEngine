// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ViewportInteractions/ViewportPanInteraction.h"
#include "BaseBehaviors/ClickDragBehavior.h"
#include "Behaviors/ViewportClickDragBehavior.h"
#include "EditorInteractionEditorContext.h"
#include "EditorViewportClientBase.h"
#include "ViewportClientNavigationHelper.h"
#include "ViewportInteractions/ViewportInteractionsBehaviorSource.h"
#include "Framework/Application/SlateApplication.h"

namespace UE::Editor::ViewportInteractions::Private
{
	/** Pans an ortho camera the same way as right-drag does (UViewportOrthoPanInteraction::OnDragDelta): the scene follows the cursor. */
	static void PanOrthoCamera(FEditorViewportClientBase& Client, float MouseDeltaX, float MouseDeltaY)
	{
		const float UnitsPerPixel = Client.GetOrthoUnitsPerPixel(Client.Viewport);
		FVector LocationDelta(-MouseDeltaX * UnitsPerPixel, MouseDeltaY * UnitsPerPixel, 0.0f);

		switch (Client.GetViewportType())
		{
		case LVT_OrthoTop:
			LocationDelta = FVector(-MouseDeltaY * UnitsPerPixel, MouseDeltaX * UnitsPerPixel, 0.0f);
			break;
		case LVT_OrthoLeft:
			LocationDelta = FVector(-MouseDeltaX * UnitsPerPixel, 0.0f, MouseDeltaY * UnitsPerPixel);
			break;
		case LVT_OrthoBack:
			LocationDelta = FVector(0.0f, -MouseDeltaX * UnitsPerPixel, MouseDeltaY * UnitsPerPixel);
			break;
		case LVT_OrthoBottom:
			LocationDelta = FVector(-MouseDeltaY * UnitsPerPixel, -MouseDeltaX * UnitsPerPixel, 0.0f);
			break;
		case LVT_OrthoRight:
			LocationDelta = FVector(MouseDeltaX * UnitsPerPixel, 0.0f, MouseDeltaY * UnitsPerPixel);
			break;
		case LVT_OrthoFront:
			LocationDelta = FVector(0.0f, MouseDeltaX * UnitsPerPixel, MouseDeltaY * UnitsPerPixel);
			break;
		case LVT_OrthoFreelook:
		case LVT_Perspective:
			break;
		}

		Client.GetViewportNavigationHelper()->LocationDelta += LocationDelta;
	}
}

UViewportPanInteraction::UViewportPanInteraction()
{
	InteractionName = UE::Editor::ViewportInteractions::PerspectivePan;
	Groups = {
		UE::Editor::ViewportInteractions::CameraDrag,
		UE::Editor::ViewportInteractions::CameraFly,
	};

	using namespace UE::Editor::ViewportInteractions;
	ViewportClickDragBehavior->SetBindings({
		FButtonBinding(EKeys::MiddleMouseButton),
		FButtonBinding(EKeys::LeftAlt).Required(false)
	});
}

bool UViewportPanInteraction::CanBeActivated() const
{
	if (Super::CanBeActivated())
	{
		if (FEditorViewportClientBase* EditorViewportClient = GetEditorViewportClient())
		{
			// Ortho views: Alt+middle-drag pans too, matching Alt+middle-drag in perspective views. Plain middle-drag is left alone
			// in ortho views. Only this class: the subclasses (move/pan, trackpad) use other buttons and stay perspective-only.
			const bool bOrthoAltPan = EditorViewportClient->IsOrtho() && IsAltDown() && GetClass() == UViewportPanInteraction::StaticClass();
			return EditorViewportClient->IsPerspective() || bOrthoAltPan;
		}
	}
	return false;
}

void UViewportPanInteraction::OnDragStart(const FInputDeviceRay& InDragStartPos)
{
	UViewportDragInteraction::OnDragStart(InDragStartPos);

	if (UViewportInteractionsBehaviorSource* BehaviorSource = GetViewportInteractionsBehaviorSource())
	{
		BehaviorSource->SetIsMouseLooking(true);
	}
}

void UViewportPanInteraction::OnDragEnd(const FInputDeviceRay& InDragEndPos)
{
	UViewportDragInteraction::OnDragEnd(InDragEndPos);

	if (UViewportInteractionsBehaviorSource* BehaviorSource = GetViewportInteractionsBehaviorSource())
	{
		BehaviorSource->SetIsMouseLooking(false);
	}
}

void UViewportPanInteraction::OnDragDelta(float InMouseDeltaX, float InMouseDeltaY)
{
	if (FEditorViewportClientBase* const EditorViewportClient = GetEditorViewportClient())
	{
		if (EditorViewportClient->IsOrtho())
		{
			UE::Editor::ViewportInteractions::Private::PanOrthoCamera(*EditorViewportClient, InMouseDeltaX, InMouseDeltaY);
			return;
		}

		// TODO: In legacy, invert would also occur when using the trackpad - possibly need to handle this in a different way with ITF?
		IEditorInteractionEditorAccess* EditorAccess = IEditorInteractionEditorAccess::GetChecked();
		PanCamera(*EditorViewportClient,
			InMouseDeltaX, InMouseDeltaY,
			EditorAccess->GetInvertMiddleMousePan(),
			// Alt should always make the pan relative to the camera
			!IsAltDown() && EditorAccess->GetWorldSpaceVerticalPan()
		);
	}
}
	
void UViewportPanInteraction::PanCamera(FEditorViewportClientBase& Client, float MouseDeltaX, float MouseDeltaY, bool bInvert, bool bUseWorldSpaceUp)
{
	FVector LocationDelta;

	const FRotator& ViewRotation = Client.GetViewRotation();
	if (bUseWorldSpaceUp)
	{
		const float Direction = bInvert ? 1.0f : -1.0f;
		const double YawRadians = FMath::DegreesToRadians(ViewRotation.Yaw);
		LocationDelta.X = MouseDeltaX * Direction * FMath::Sin(YawRadians);
		LocationDelta.Y = MouseDeltaX * -Direction * FMath::Cos(YawRadians);
		LocationDelta.Z = Direction * MouseDeltaY;
	}
	else
	{
		LocationDelta = FQuat(ViewRotation) * FVector( 0.0f, MouseDeltaX, -MouseDeltaY) * (bInvert ? -1.0f : 1.0f);
	}

	FVector& ViewportLocationDelta = Client.GetViewportNavigationHelper()->LocationDelta;
	ViewportLocationDelta += LocationDelta;
}

UViewportMovePanInteraction::UViewportMovePanInteraction()
{
	InteractionName = TEXT("Perspective Move/Pan");
	
	ViewportClickDragBehavior->SetBindings({
		EKeys::LeftMouseButton,
		EKeys::RightMouseButton
	});
}

void UViewportMovePanInteraction::OnDragDelta(float InMouseDeltaX, float InMouseDeltaY)
{
	if (FEditorViewportClientBase* const EditorViewportClient = GetEditorViewportClient())
	{
		PanCamera(*EditorViewportClient, InMouseDeltaX, InMouseDeltaY, /* Invert */ false, /* World Space up */ true);
	}
}

UViewportTrackpadPanInteraction::UViewportTrackpadPanInteraction()
{
	InteractionName = TEXT("Perspective Trackpad Pan");
	
	ViewportClickDragBehavior->SetBindings({ EKeys::RightMouseButton });
}

bool UViewportTrackpadPanInteraction::CanBeActivated() const
{
	return IsEnabled() && FSlateApplication::Get().IsUsingTrackpad();	
}
