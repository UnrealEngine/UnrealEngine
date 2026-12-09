// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Host/MountInspectorInputProcessor.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

#include "Engine/Console.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "InputCoreTypes.h"
#include "Input/Events.h"
#include "ViewModel/MountInspectorViewModel.h"
#include "Widgets/SWidget.h"

namespace UE::MountInspector::Private
{

static bool TryGetGamepadAction(const FKey& Key, EMountInspectorAction& OutAction)
{
	if (Key == EKeys::Gamepad_DPad_Up || Key == EKeys::Gamepad_LeftStick_Up)
	{
		OutAction = EMountInspectorAction::Up;
	}
	else if (Key == EKeys::Gamepad_DPad_Down || Key == EKeys::Gamepad_LeftStick_Down)
	{
		OutAction = EMountInspectorAction::Down;
	}
	else if (Key == EKeys::Gamepad_DPad_Left || Key == EKeys::Gamepad_LeftStick_Left)
	{
		OutAction = EMountInspectorAction::Collapse;
	}
	else if (Key == EKeys::Gamepad_DPad_Right || Key == EKeys::Gamepad_LeftStick_Right)
	{
		OutAction = EMountInspectorAction::Expand;
	}
	else if (Key == EKeys::Gamepad_LeftShoulder)
	{
		OutAction = EMountInspectorAction::PrevTab;
	}
	else if (Key == EKeys::Gamepad_RightShoulder)
	{
		OutAction = EMountInspectorAction::NextTab;
	}
	else if (Key == EKeys::Gamepad_LeftTrigger)
	{
		OutAction = EMountInspectorAction::PageUp;
	}
	else if (Key == EKeys::Gamepad_RightTrigger)
	{
		OutAction = EMountInspectorAction::PageDown;
	}
	else if (Key == EKeys::Gamepad_FaceButton_Bottom)
	{
		OutAction = EMountInspectorAction::Activate;
	}
	else if (Key == EKeys::Gamepad_FaceButton_Right)
	{
		OutAction = EMountInspectorAction::Cancel;
	}
	else if (Key == EKeys::Gamepad_FaceButton_Left)
	{
		OutAction = EMountInspectorAction::CycleStateFilter;
	}
	else if (Key == EKeys::Gamepad_FaceButton_Top)
	{
		OutAction = EMountInspectorAction::Refresh;
	}
	else if (Key == EKeys::Gamepad_Special_Left)
	{
		OutAction = EMountInspectorAction::OpenOptions;
	}
	else if (Key == EKeys::Gamepad_RightThumbstick)
	{
		OutAction = EMountInspectorAction::ShowInContainers;
	}
	else
	{
		return false;
	}

	return true;
}

static bool IsGameConsoleActive()
{
	return GEngine != nullptr
		&& GEngine->GameViewport != nullptr
		&& GEngine->GameViewport->ViewportConsole != nullptr
		&& GEngine->GameViewport->ViewportConsole->ConsoleActive();
}

/** Only these actions repeat while the key is held. The others do something once per press. */
static bool IsRepeatableAction(EMountInspectorAction Action)
{
	return Action == EMountInspectorAction::Up
		|| Action == EMountInspectorAction::Down
		|| Action == EMountInspectorAction::PageUp
		|| Action == EMountInspectorAction::PageDown;
}

static bool IsTextInputFocused(FSlateApplication& SlateApp)
{
	const TSharedPtr<SWidget> FocusedWidget = SlateApp.GetKeyboardFocusedWidget();
	if (!FocusedWidget.IsValid())
	{
		return false;
	}

	static const FName EditableTextType("SEditableText");
	static const FName MultiLineEditableTextType("SMultiLineEditableText");
	const FName FocusedType = FocusedWidget->GetType();
	return FocusedType == EditableTextType || FocusedType == MultiLineEditableTextType;
}

static bool TryGetKeyboardAction(const FKeyEvent& KeyEvent, EMountInspectorAction& OutAction)
{
	const FKey Key = KeyEvent.GetKey();

	if (Key == EKeys::Up)
	{
		OutAction = EMountInspectorAction::Up;
	}
	else if (Key == EKeys::Down)
	{
		OutAction = EMountInspectorAction::Down;
	}
	else if (Key == EKeys::PageUp)
	{
		OutAction = EMountInspectorAction::PageUp;
	}
	else if (Key == EKeys::PageDown)
	{
		OutAction = EMountInspectorAction::PageDown;
	}
	else if (Key == EKeys::Left)
	{
		OutAction = EMountInspectorAction::Collapse;
	}
	else if (Key == EKeys::Right)
	{
		OutAction = EMountInspectorAction::Expand;
	}
	else if (Key == EKeys::Tab && KeyEvent.IsControlDown())
	{
		OutAction = KeyEvent.IsShiftDown() ? EMountInspectorAction::PrevTab : EMountInspectorAction::NextTab;
	}
	else if (Key == EKeys::Enter && KeyEvent.IsControlDown())
	{
		OutAction = EMountInspectorAction::ShowInContainers;
	}
	else if (Key == EKeys::Enter)
	{
		OutAction = EMountInspectorAction::Activate;
	}
	else if (Key == EKeys::F2)
	{
		OutAction = EMountInspectorAction::CycleStateFilter;
	}
	else if (Key == EKeys::F5)
	{
		OutAction = EMountInspectorAction::Refresh;
	}
	else if (Key == EKeys::Escape)
	{
		OutAction = EMountInspectorAction::Cancel;
	}
	else
	{
		return false;
	}

	return true;
}

} // namespace UE::MountInspector::Private

FMountInspectorInputProcessor::FMountInspectorInputProcessor(const TSharedRef<FMountInspectorViewModel>& InViewModel)
	: ViewModel(InViewModel)
{
}

void FMountInspectorInputProcessor::Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor)
{
}

bool FMountInspectorInputProcessor::HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent)
{
	EMountInspectorAction Action;
	if (InKeyEvent.GetKey().IsGamepadKey())
	{
		const bool bTryAction = UE::MountInspector::Private::TryGetGamepadAction(InKeyEvent.GetKey(), Action);
		if (bTryAction && (!InKeyEvent.IsRepeat() || UE::MountInspector::Private::IsRepeatableAction(Action)))
		{
			ViewModel->HandleAction(Action);
		}

		return true;
	}

	// The game console and open menus, such as a combo box dropdown, own every key while they are open, including Escape.
	if (UE::MountInspector::Private::IsGameConsoleActive() || SlateApp.AnyMenusVisible())
	{
		return false;
	}

	// While the filter text box has focus, every key except Escape belongs to it.
	if (InKeyEvent.GetKey() != EKeys::Escape && UE::MountInspector::Private::IsTextInputFocused(SlateApp))
	{
		return false;
	}

	// A repeat can stop mapping to an action when a modifier is released, such as Ctrl after Ctrl+Tab. Its press was consumed,
	// so the repeat is consumed too, or Slate would see repeats and a release without the press.
	if (!UE::MountInspector::Private::TryGetKeyboardAction(InKeyEvent, Action))
	{
		return InKeyEvent.IsRepeat() && ConsumedKeys.Contains(InKeyEvent.GetKey());
	}

	// A repeat of a one-shot action does nothing, and is consumed only if the first press was.
	if (InKeyEvent.IsRepeat() && !UE::MountInspector::Private::IsRepeatableAction(Action))
	{
		return ConsumedKeys.Contains(InKeyEvent.GetKey());
	}

	// A key is only consumed if the view model did something with it, so a focused button or combo box still gets the rest.
	if (ViewModel->HandleAction(Action))
	{
		ConsumedKeys.Add(InKeyEvent.GetKey());
		return true;
	}

	return false;
}

bool FMountInspectorInputProcessor::HandleKeyUpEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent)
{
	if (InKeyEvent.GetKey().IsGamepadKey())
	{
		return true;
	}

	// Consume the release of a key whose press was consumed, so the game does not see a release without a press while the panel is open.
	// A key still held when the panel closes is released after this processor is gone, and that release reaches the game.
	return ConsumedKeys.Remove(InKeyEvent.GetKey()) > 0;
}

bool FMountInspectorInputProcessor::HandleAnalogInputEvent(FSlateApplication& SlateApp, const FAnalogInputEvent& InAnalogInputEvent)
{
	return InAnalogInputEvent.GetKey().IsGamepadKey();
}

const TCHAR* FMountInspectorInputProcessor::GetDebugName() const
{
	return TEXT("MountInspector");
}

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
