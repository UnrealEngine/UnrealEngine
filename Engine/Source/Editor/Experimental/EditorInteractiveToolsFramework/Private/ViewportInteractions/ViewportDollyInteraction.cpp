// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ViewportInteractions/ViewportDollyInteraction.h"

#include "ViewportClientNavigationHelper.h"
#include "ViewportInteractions/ViewportInteractionsBehaviorSource.h"
#include "EditorInteractionEditorContext.h"
#include "EditorViewportClientBase.h"

UViewportDollyInteraction::UViewportDollyInteraction()
{
	using namespace UE::Editor::ViewportInteractions;
	InteractionName = PerspectiveDolly;
	
	NormalBindings = FButtonBindings({
		FButtonBinding(EKeys::RightMouseButton).TriggersStart(),
		FButtonBinding(EKeys::LeftAlt).RequiredToContinue(false)
	});
	
	CameraLockedBindings = FButtonBindings({
		FButtonBinding(EKeys::RightMouseButton).TriggersStart(),
		FButtonBinding(EKeys::LeftAlt).Required(false)
	});
	
	ViewportClickDragBehavior->SetBindings(UViewportClickDragBehavior::FGetBindingsDelegate::CreateUObject(this, &UViewportDollyInteraction::GetBindings));
	
	// Legacy also included this combination binding:
	UViewportClickDragBehavior* AlternativeBindingBehavior = NewObject<UViewportClickDragBehavior>();
	
	AlternativeBindingBehavior->Initialize(this);
	AlternativeBindingBehavior->SetBindings({
		FButtonBinding(EKeys::LeftMouseButton).TriggersStart(),
		FButtonBinding(EKeys::MiddleMouseButton).TriggersStart(),
		FButtonBinding(EKeys::LeftAlt).RequiredToContinue(false)
	});
	
	RegisterInputBehavior(AlternativeBindingBehavior);
}

bool UViewportDollyInteraction::CanBeActivated() const
{
	if (IsEnabled())
	{
		if (FEditorViewportClientBase* Client = GetEditorViewportClient())
		{
			return Client->IsPerspective();
		}
	}
	return false;
}

void UViewportDollyInteraction::OnDragStart(const FInputDeviceRay& InDragStartPos)
{
	UViewportDragInteraction::OnDragStart(InDragStartPos);
	
	if (UViewportInteractionsBehaviorSource* BehaviorSource = GetViewportInteractionsBehaviorSource())
	{
		BehaviorSource->SetIsMouseLooking(true);
	}
}

void UViewportDollyInteraction::OnDragEnd(const FInputDeviceRay& InDragEndPos)
{
	UViewportDragInteraction::OnDragEnd(InDragEndPos);
	
	if (UViewportInteractionsBehaviorSource* BehaviorSource = GetViewportInteractionsBehaviorSource())
	{
		BehaviorSource->SetIsMouseLooking(false);
	}
}

void UViewportDollyInteraction::OnDragDelta(float InMouseDeltaX, float InMouseDeltaY)
{
	if (FEditorViewportClientBase* Client = GetEditorViewportClient())
	{
		if (FViewportClientNavigationHelper* Helper = Client->GetViewportNavigationHelper())
		{
			IEditorInteractionEditorAccess* EditorAccess = IEditorInteractionEditorAccess::GetChecked();
			const float Direction = EditorAccess->GetInvertRightMouseDollyYAxis() ? -1.0f : 1.0f;
			// TODO: Switch to using GetMouseSensitivty()?
			Helper->OrbitDelta.Z += (InMouseDeltaX + InMouseDeltaY * Direction);
		}
	}
}

const UE::Editor::ViewportInteractions::FButtonBindings& UViewportDollyInteraction::GetBindings() const
{
	if (FEditorViewportClientBase* Client = GetEditorViewportClient())
	{
		if (Client->IsCameraLocked())
		{
			return CameraLockedBindings;
		}
	}
	return NormalBindings;
}

