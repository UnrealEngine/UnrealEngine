// Copyright Epic Games, Inc. All Rights Reserved.

#include "ViewportInteractions/ViewportCameraTranslateInteraction.h"
#include "BaseBehaviors/KeyInputBehavior.h"
#include "CameraController.h"
#include "EditorViewportClient.h"
#include "ViewportClientNavigationHelper.h"
#include "ViewportInteractions/ViewportInteractionsBehaviorSource.h"

UViewportCameraTranslateInteraction::UViewportCameraTranslateInteraction()
{
	ToolType = UE::Editor::ViewportInteractions::CameraTranslate;
	InteractionName = TEXT("Camera Translate");

	// Camera translate
	UKeyInputBehavior* KeyInputBehavior = NewObject<UKeyInputBehavior>();
	KeyInputBehavior->Initialize(this, GetKeys());
	KeyInputBehavior->SetDefaultPriority(UE::Editor::ViewportInteractions::VIEWPORT_INTERACTIONS_DEFAULT_PRIORITY);
	KeyInputBehavior->bRequireAllKeys = false;
	KeyInputBehavior->ModifierCheckFunc = [this](const FInputDeviceState& InputDeviceState) {
		bool bResult = true;

		if (InputDeviceState.InputDevice == EInputDevices::Keyboard)
		{
			using namespace UE::Editor::ViewportInteractions;

			const FKey& ActiveKey = InputDeviceState.Keyboard.ActiveKey.Button;

			// These commands should only be capture if a mouse button is down (defaults are W/A/S/D/R/F/Q/E)
			if (CommandMatchesKey(FViewportNavigationCommands::Get().Forward, ActiveKey) ||
				CommandMatchesKey(FViewportNavigationCommands::Get().Backward, ActiveKey) ||
				CommandMatchesKey(FViewportNavigationCommands::Get().Right, ActiveKey) ||
				CommandMatchesKey(FViewportNavigationCommands::Get().Left, ActiveKey) ||
				CommandMatchesKey(FViewportNavigationCommands::Get().WorldUp, ActiveKey) ||
				CommandMatchesKey(FViewportNavigationCommands::Get().WorldDown, ActiveKey) ||
				CommandMatchesKey(FViewportNavigationCommands::Get().LocalUp, ActiveKey) ||
				CommandMatchesKey(FViewportNavigationCommands::Get().LocalDown, ActiveKey))
			{
				bResult = IsAnyMouseButtonDown(); 
			}
		}

		return bResult;
	};
	KeyInputBehaviorWeak = KeyInputBehavior;

	RegisterInputBehavior(KeyInputBehavior);
}

void UViewportCameraTranslateInteraction::OnKeyPressed(const FKey& InKeyID)
{
	if (IsEnabled())
	{
		constexpr bool bIsPressed = true;
		UpdateKeyState(InKeyID, bIsPressed);
	}
}

void UViewportCameraTranslateInteraction::OnKeyReleased(const FKey& InKeyID)
{
	if (IsEnabled())
	{
		constexpr bool bIsPressed = false;
		UpdateKeyState(InKeyID, bIsPressed);
	}
}
void UViewportCameraTranslateInteraction::OnForceEndCapture()
{
	ForwardBackwardImpulse = 0.0f;
	RightLeftImpulse = 0.0f;
	WorldUpDownImpulse = 0.0f;
	LocalUpDownImpulse = 0.0f;
}

void UViewportCameraTranslateInteraction::Tick(float InDeltaTime) const
{
	if (ForwardBackwardImpulse != 0 || RightLeftImpulse != 0 || WorldUpDownImpulse != 0 || LocalUpDownImpulse != 0)
	{
		if (FEditorViewportClient* EditorViewportClient = GetEditorViewportClient())
		{
			if (FViewportClientNavigationHelper* NavigationHelper = EditorViewportClient->GetViewportNavigationHelper())
			{
				FCameraControllerUserImpulseData& ImpulseDataDelta = NavigationHelper->ImpulseDataDelta;
				ImpulseDataDelta.MoveForwardBackwardImpulse += ForwardBackwardImpulse;
				ImpulseDataDelta.MoveRightLeftImpulse += RightLeftImpulse;
				ImpulseDataDelta.MoveWorldUpDownImpulse += WorldUpDownImpulse;
				ImpulseDataDelta.MoveLocalUpDownImpulse += LocalUpDownImpulse;
			}
		}
	}
}

void UViewportCameraTranslateInteraction::UpdateKeyState(const FKey& InKeyID, bool bInIsPressed)
{
	using namespace UE::Editor::ViewportInteractions;

	constexpr float ImpulseValue = 1.0f;

	const bool bMouseButtonDownOrRelease = IsAnyMouseButtonDown() || !bInIsPressed;

	// Forward/Backward
	if ((CommandMatchesKey(FViewportNavigationCommands::Get().Forward, InKeyID) && bMouseButtonDownOrRelease)
		|| InKeyID == EKeys::NumPadEight || InKeyID == EKeys::Up)
	{
		ForwardBackwardImpulse = bInIsPressed ? ImpulseValue : 0.0f;
	}
	else if ((CommandMatchesKey(FViewportNavigationCommands::Get().Backward, InKeyID) && bMouseButtonDownOrRelease)
			 || InKeyID == EKeys::NumPadTwo || InKeyID == EKeys::Down)
	{
		ForwardBackwardImpulse = bInIsPressed ? -ImpulseValue : 0.0f;
	}
	// Right/Left
	else if ((CommandMatchesKey(FViewportNavigationCommands::Get().Right, InKeyID) && bMouseButtonDownOrRelease)
			 || InKeyID == EKeys::NumPadSix || InKeyID == EKeys::Right)
	{
		RightLeftImpulse = bInIsPressed ? ImpulseValue : 0.0f;
	}
	else if ((CommandMatchesKey(FViewportNavigationCommands::Get().Left, InKeyID) && bMouseButtonDownOrRelease)
			 || InKeyID == EKeys::NumPadFour || InKeyID == EKeys::Left)
	{
		RightLeftImpulse = bInIsPressed ? -ImpulseValue : 0.0f;
	}
	// World Up/Down
	else if ((CommandMatchesKey(FViewportNavigationCommands::Get().WorldUp, InKeyID) && bMouseButtonDownOrRelease)
			 || InKeyID == EKeys::NumPadNine)
	{
		WorldUpDownImpulse = bInIsPressed ? ImpulseValue : 0.0f;
	}
	else if ((CommandMatchesKey(FViewportNavigationCommands::Get().WorldDown, InKeyID) && bMouseButtonDownOrRelease)
			 || InKeyID == EKeys::NumPadSeven)
	{
		WorldUpDownImpulse = bInIsPressed ? -ImpulseValue : 0.0f;
	}
	// Local Up/Down
	else if (CommandMatchesKey(FViewportNavigationCommands::Get().LocalUp, InKeyID) && bMouseButtonDownOrRelease)
	{
		LocalUpDownImpulse = bInIsPressed ? ImpulseValue : 0.0f;
	}
	else if (CommandMatchesKey(FViewportNavigationCommands::Get().LocalDown, InKeyID) && bMouseButtonDownOrRelease)
	{
		LocalUpDownImpulse = bInIsPressed ? -ImpulseValue : 0.0f;
	}
}

TArray<FKey> UViewportCameraTranslateInteraction::GetKeys() const
{
	TArray<FKey> Keys = { EKeys::Add, EKeys::Subtract };

	// Key Mappings (Command Info based)
	// Iterate through all key mappings to generate key state flags
	for (int32 i = 0; i < static_cast<uint8>(EMultipleKeyBindingIndex::NumChords); ++i)
	{
		EMultipleKeyBindingIndex ChordIndex = static_cast<EMultipleKeyBindingIndex>(i);
		TArray<FKey> KeysFromChords;

		// Retrieve command based keys
		for (const TSharedPtr<FUICommandInfo>& Command : GetCommands())
		{
			KeysFromChords.Add(Command->GetActiveChord(ChordIndex)->Key);
		}

		Keys.Append(KeysFromChords);
	}

	// Hardcoded numpad keys
	if (bUseNumpadKey)
	{
		TArray<FKey> OtherKeys = { EKeys::NumPadTwo,   EKeys::NumPadFour,  EKeys::NumPadSix,
								   EKeys::NumPadSeven, EKeys::NumPadEight, EKeys::NumPadNine };

		Keys.Append(OtherKeys);
	}

	// Hardcoded
	Keys.Append({ EKeys::Up, EKeys::Down, EKeys::Right, EKeys::Left });

	return Keys;
}

void UViewportCameraTranslateInteraction::OnCommandChordChanged()
{
	if (TStrongObjectPtr<UKeyInputBehavior> KeyInputBehaviorPinned = KeyInputBehaviorWeak.Pin())
	{
		KeyInputBehaviorPinned->Initialize(this, GetKeys());
	}
}

TArray<TSharedPtr<FUICommandInfo>> UViewportCameraTranslateInteraction::GetCommands() const
{
	if (FViewportNavigationCommands::IsRegistered())
	{
		return {
			FViewportNavigationCommands::Get().Forward, FViewportNavigationCommands::Get().Backward,
			FViewportNavigationCommands::Get().Right,   FViewportNavigationCommands::Get().Left,
			FViewportNavigationCommands::Get().WorldUp, FViewportNavigationCommands::Get().WorldDown,
			FViewportNavigationCommands::Get().LocalUp, FViewportNavigationCommands::Get().LocalDown,
		};
	}

	return {};
}
