// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TedsViewportPickerInteraction.h"

#include "BaseBehaviors/MouseHoverBehavior.h"
#include "EditorModeTedsViewportPicker.h"

UTedsViewportPickerInteraction::UTedsViewportPickerInteraction()
{
	InteractionName = TEXT("Teds Viewport Picker Interaction");
	Groups = { UE::Editor::ViewportInteractions::ViewportClick };
}

void UTedsViewportPickerInteraction::BuildBehaviors()
{
	Super::BuildBehaviors();

	using namespace UE::Editor::ViewportInteractions;

	if (UViewportClickBehavior* ClickBehavior = ClickBehaviorWeak.Get())
	{
		ClickBehavior->SetBindings({
			EKeys::LeftMouseButton
		});

		// Beat the normal click, but still work with drags.
		ClickBehavior->SetDefaultPriority(FInputCapturePriority(CLICK_PRIORITY).MakeHigher(VIEWPORT_INTERACTION_PARTIAL_STEP));
	}

	UMouseHoverBehavior* HoverBehavior = NewObject<UMouseHoverBehavior>();
	HoverBehavior->Initialize(this);
	HoverBehavior->SetDefaultPriority(FInputCapturePriority::DEFAULT_TOOL_PRIORITY);
	RegisterInputBehavior(HoverBehavior);
}

void UTedsViewportPickerInteraction::OnClickDown(const FInputDeviceRay& InClickPos)
{
	if (!OnUpdateHover(InClickPos))
	{
		SetMouseCursorOverride(EMouseCursor::Default);
	}
}

FInputRayHit UTedsViewportPickerInteraction::BeginHoverSequenceHitTest(const FInputDeviceRay& PressPos)
{
	if (GetHitProxy(PressPos))
	{
		return FInputRayHit(0.0);
	}
	return FInputRayHit();
}

void UTedsViewportPickerInteraction::OnBeginHover(const FInputDeviceRay& DevicePos)
{
	OnUpdateHover(DevicePos);
}

bool UTedsViewportPickerInteraction::OnUpdateHover(const FInputDeviceRay& DevicePos)
{
	if (const TSharedPtr<FEdModeTedsViewportPicker> Mode = WeakMode.Pin())
	{
		Mode->UpdateHovered(GetHitProxy(DevicePos));
		SetMouseCursorOverride(Mode->PickState == UE::Editor::DataStorage::Picker::ETedsViewportPickState::OverObject ? EMouseCursor::EyeDropper : EMouseCursor::SlashedCircle);
		return true;
	}
	return false;
}

void UTedsViewportPickerInteraction::OnEndHover()
{
	// The hover sequence ends once the cursor is no longer over anything with a hit proxy, which won't run another OnUpdateHover.
	// So drop the hovered object here or the mode keeps reporting the last one.
	if (const TSharedPtr<FEdModeTedsViewportPicker> Mode = WeakMode.Pin())
	{
		Mode->ClearHovered();
	}
	ClearMouseCursorOverride();
}

void UTedsViewportPickerInteraction::SetMode(const TSharedPtr<FEdModeTedsViewportPicker>& InMode)
{
	WeakMode = InMode;
}

void UTedsViewportPickerInteraction::ProcessClick_Internal(const FViewportClick& InViewportClick, HHitProxy* InHitProxy, FSceneView& View)
{
	if (const TSharedPtr<FEdModeTedsViewportPicker> Mode = WeakMode.Pin())
	{
		ClearMouseCursorOverride();
		Mode->OnTrySelect(InHitProxy);
	}
}
