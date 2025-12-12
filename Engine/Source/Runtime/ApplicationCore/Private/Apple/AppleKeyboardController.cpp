// Copyright Epic Games, Inc. All Rights Reserved.

#include "AppleKeyboardController.h"

#include "AppleControllerInterface.h"

#include "GenericPlatform/GenericApplicationMessageHandler.h"
#include "HAL/PlatformTime.h"

#import <GameController/GCControllerButtonInput.h>
#import <GameController/GCKeyboard.h>
#import <GameController/GCKeyboardInput.h>
#import <GameController/GCKeyCodes.h>

#include "HAL/IConsoleManager.h"
#include "Misc/CoreDelegates.h"
#include "Misc/ScopeRWLock.h"

namespace Apple::Cvars
{
	static bool bEnableGCKeyboardSupport = true;
	static FAutoConsoleVariableRef CVarEnableGCKeyboardSupport(
				TEXT("input.apple.enablegckeyboardsupport"),
				bEnableGCKeyboardSupport,
				TEXT("If set to false, the implementation for GCKeyboard support will tell the rest of the system that no keyboard is connected"));
}

FAppleKeyboardController::FAppleKeyboardController(const TSharedRef<FGenericApplicationMessageHandler>& InMessageHandler) : MessageHandler(InMessageHandler)
{
	if (@available(macOS 11.0, iOS 14.0, tvOS 14.0, *))
	{
		RegisterNonPrintableKeys();
		
		ConnectedEventObserverID = [[NSNotificationCenter defaultCenter] addObserverForName:GCKeyboardDidConnectNotification 
																		object:nil
																		queue:[NSOperationQueue mainQueue]
																		usingBlock:^(NSNotification* Notification) { HandleKeyboardConnected(); }];
		
		DisconnectedEventObserverID = [[NSNotificationCenter defaultCenter] addObserverForName:GCKeyboardDidDisconnectNotification
																			object:nil 
																			queue:[NSOperationQueue mainQueue]
																			usingBlock:^(NSNotification* Notification) { HandleKeyboardDisconnected(); }];
		
		FCoreDelegates::ApplicationHasEnteredForegroundDelegate.AddRaw(this, &FAppleKeyboardController::ForceUpdatePressedKeysState);
		
		if (!bHandledKeyboardConnection && GCKeyboard.coalescedKeyboard)
		{
			HandleKeyboardConnected();
		}
		
		bIsInitialized = true;
	}
	else
	{
		UE_LOG(LogAppleController, Warning, TEXT("GCKeyboard API is not available in the current OS version. Physical keyboad dupport via FAppleKeyboardController will not be available."));	
	}
}

FAppleKeyboardController::~FAppleKeyboardController()
{
	if (@available(macOS 11.0, iOS 14.0, tvOS 14.0, *))
	{
		if (ConnectedEventObserverID)
		{
			[[NSNotificationCenter defaultCenter] removeObserver:ConnectedEventObserverID];
		}
		
		if (DisconnectedEventObserverID)
		{
			[[NSNotificationCenter defaultCenter] removeObserver:DisconnectedEventObserverID];
		}
		
		GCKeyboardInput* KeyboardInput = GCKeyboard.coalescedKeyboard ? GCKeyboard.coalescedKeyboard.keyboardInput : nullptr;
		if (KeyboardInput)
		{
			KeyboardInput.keyChangedHandler = nil;
		}
		
		FCoreDelegates::ApplicationHasEnteredForegroundDelegate.RemoveAll(this);
	}
}

void FAppleKeyboardController::SetMessageHandler(const TSharedRef<FGenericApplicationMessageHandler>& InMessageHandler)
{
	MessageHandler = InMessageHandler;
}

bool FAppleKeyboardController::IsPrintableKey(uint32 KeyCode) const
{
	return !NonPrintableKeys.Contains(KeyCode);
}

bool FAppleKeyboardController::IsPrintableChar(TCHAR InChar) const
{
	const bool bIsPrintableASCII = InChar >= 32 && InChar <= 126;
	const bool bIsPrintableUnicode = InChar > 160;
	const bool bIsBackspace = InChar == '\b';
	return bIsPrintableASCII || bIsPrintableUnicode || bIsBackspace;
}

void FAppleKeyboardController::RegisterNonPrintableKeys()
{
	// If more keys are added, increase this number to match
	constexpr int32 NonPrintableKeysNum = 35;
	NonPrintableKeys.Reserve(NonPrintableKeysNum);
	
	NonPrintableKeys.Emplace(GCKeyCodeF1);
	NonPrintableKeys.Emplace(GCKeyCodeF2);
	NonPrintableKeys.Emplace(GCKeyCodeF3);
	NonPrintableKeys.Emplace(GCKeyCodeF4);
	NonPrintableKeys.Emplace(GCKeyCodeF5);
	NonPrintableKeys.Emplace(GCKeyCodeF6);
	NonPrintableKeys.Emplace(GCKeyCodeF7);
	NonPrintableKeys.Emplace(GCKeyCodeF8);
	NonPrintableKeys.Emplace(GCKeyCodeF9);
	NonPrintableKeys.Emplace(GCKeyCodeF10);
	NonPrintableKeys.Emplace(GCKeyCodeF11);
	NonPrintableKeys.Emplace(GCKeyCodeF12);
	NonPrintableKeys.Emplace(GCKeyCodePause);
	NonPrintableKeys.Emplace(GCKeyCodeInsert);
	NonPrintableKeys.Emplace(GCKeyCodeHome);
	NonPrintableKeys.Emplace(GCKeyCodePageUp);
	NonPrintableKeys.Emplace(GCKeyCodeEnd);
	NonPrintableKeys.Emplace(GCKeyCodePageDown);
	NonPrintableKeys.Emplace(GCKeyCodeRightArrow);
	NonPrintableKeys.Emplace(GCKeyCodeLeftArrow);
	NonPrintableKeys.Emplace(GCKeyCodeDownArrow);
	NonPrintableKeys.Emplace(GCKeyCodeUpArrow);
	NonPrintableKeys.Emplace(GCKeyCodeDeleteForward);
	NonPrintableKeys.Emplace(GCKeyCodeLeftShift);
	NonPrintableKeys.Emplace(GCKeyCodeRightShift);
	NonPrintableKeys.Emplace(GCKeyCodeLeftAlt);
	NonPrintableKeys.Emplace(GCKeyCodeRightAlt);
	NonPrintableKeys.Emplace(GCKeyCodeRightGUI);
	NonPrintableKeys.Emplace(GCKeyCodeLeftGUI);
	NonPrintableKeys.Emplace(GCKeyCodeRightControl);
	NonPrintableKeys.Emplace(GCKeyCodeLeftControl);
	NonPrintableKeys.Emplace(GCKeyCodeReturnOrEnter);
	NonPrintableKeys.Emplace(GCKeyCodeEscape);
	NonPrintableKeys.Emplace(GCKeyCodeCapsLock);
}

void FAppleKeyboardController::SendControllerEvents()
{
	if (!bIsInitialized)
	{
		return;
	}

	const double CurrentTime = FPlatformTime::Seconds();
	FDeferredEvent CurrentEvent;
	while (DeferredKeyEvents.Dequeue(CurrentEvent))
	{
		UpdateEventTracking(CurrentEvent, CurrentTime);
		DispatchEvent(CurrentEvent);
	}
	
	UpdateAndDispatchRepeatEvents();
}

void FAppleKeyboardController::HandleKeyChangeEvent(GCKeyCode keyCode, BOOL pressed) 
{ 
	if (bIsKeyboardInhibited)
	{
		return;
	}
	
	// Currently character related Key Down and Key Up events are processed from UI Kit
	// because GC Keyboard API does not provided the required keyboard layout and character translation information
	if (IsPrintableKey(keyCode))
	{
		return;
	}

	FDeferredEvent NewKeyEvent;
	NewKeyEvent.KeyEventType = pressed ? EKeyEvent::KeyDown : EKeyEvent::KeyUp;
	NewKeyEvent.GCKeyCode = keyCode;
	NewKeyEvent.TranslatedKeyCode = KeyCodeToPlatformCodeTranslator.IsBound() ? KeyCodeToPlatformCodeTranslator.Execute(*NewKeyEvent.GCKeyCode) : *NewKeyEvent.GCKeyCode;
	NewKeyEvent.CharCode = KeyCodeToCharTranslator.IsBound() ? KeyCodeToCharTranslator.Execute(*NewKeyEvent.GCKeyCode) : 0;
	
	UE_LOG(LogAppleController, Verbose, TEXT("[GC AppleKeyboardController %hs] Key State Changed | GC KeyCode [%u] | State [%s]"), __func__, *NewKeyEvent.GCKeyCode, pressed ? TEXT("True") : TEXT("False"));
	
	DeferredKeyEvents.Enqueue(NewKeyEvent);
}

void FAppleKeyboardController::QueueExternalKeyChangeEvent(const FDeferredEvent& InExternalKeyEvent)
{
	if (bIsKeyboardInhibited)
	{
		return;
	}

	UE_LOG(LogAppleController, Verbose, TEXT("[GC AppleKeyboardController %hs] Key State Changed | KeyCode [%u] | State [%s]"), __func__, InExternalKeyEvent.TranslatedKeyCode, InExternalKeyEvent.KeyEventType ==  EKeyEvent::KeyDown ? TEXT("True") : TEXT("False"));
	
	DeferredKeyEvents.Enqueue(InExternalKeyEvent);
}

void FAppleKeyboardController::QueueOneOffExternalKeyEvent(const FDeferredEvent& InExternalKeyEvent)
{
	if (bIsKeyboardInhibited)
	{
		return;
	}
	
	FDeferredEvent EventCopy = InExternalKeyEvent;
	
	EventCopy.KeyEventType = EKeyEvent::KeyDown;
	QueueExternalKeyChangeEvent(EventCopy);
	
	EventCopy.KeyEventType = EKeyEvent::KeyUp;
	QueueExternalKeyChangeEvent(EventCopy);
	
	UE_LOG(LogAppleController, Verbose, TEXT("[GC AppleKeyboardController %hs] Key State Changed | KeyCode [%u] | State [%s]"), __func__, InExternalKeyEvent.TranslatedKeyCode, InExternalKeyEvent.KeyEventType ==  EKeyEvent::KeyDown ? TEXT("True") : TEXT("False"));	
}

FModifierKeysState FAppleKeyboardController::GetModifierKeys() const
{
	return CurrentModifierKeys.ToUEModifierKeyStates();
}

void FAppleKeyboardController::SetGCKeyCodeToPlatformCodeTranslator(const FKeyCodeTranslator& InExternalTranslatorDelegate)
{
	KeyCodeToPlatformCodeTranslator = InExternalTranslatorDelegate;
}

void FAppleKeyboardController::SetGCKeyCodeToCharTranslator(const FKeyCodeTranslator& InExternalTranslatorDelegate)
{
	KeyCodeToCharTranslator = InExternalTranslatorDelegate;
}

void FAppleKeyboardController::ProcessModifierKeyEvent(const FDeferredEvent& InDeferredEvent)
{
	UpdateModifierKeyState(CurrentModifierKeys.bAreCapsLocked, GCKeyCodeCapsLock, InDeferredEvent);
	UpdateModifierKeyState(CurrentModifierKeys.bIsLeftAltDown, GCKeyCodeLeftAlt, InDeferredEvent);
	UpdateModifierKeyState(CurrentModifierKeys.bIsLeftCommandDown, GCKeyCodeLeftGUI, InDeferredEvent);
	UpdateModifierKeyState(CurrentModifierKeys.bIsLeftControlDown, GCKeyCodeLeftControl, InDeferredEvent);
	UpdateModifierKeyState(CurrentModifierKeys.bIsLeftShiftDown, GCKeyCodeLeftShift, InDeferredEvent);
	UpdateModifierKeyState(CurrentModifierKeys.bIsRightAltDown, GCKeyCodeRightAlt, InDeferredEvent);
	UpdateModifierKeyState(CurrentModifierKeys.bIsRightCommandDown, GCKeyCodeRightGUI, InDeferredEvent);
	UpdateModifierKeyState(CurrentModifierKeys.bIsRightControlDown, GCKeyCodeRightControl, InDeferredEvent);
	UpdateModifierKeyState(CurrentModifierKeys.bIsRightShiftDown, GCKeyCodeRightShift, InDeferredEvent);
}

FAppleKeyboardController::EKeyEvent FAppleKeyboardController::GetUpdatedKeyStateForKey(const FDeferredEvent& InDeferredEvent)
{
	GCKeyboardInput* KeyboardInput = GCKeyboard.coalescedKeyboard ? GCKeyboard.coalescedKeyboard.keyboardInput : nullptr;

	// We might be tracking external key events, for these we don't have an easy way to track the current state.
	// This method is used mainly for refreshing the local state after something outside the normal update loop happened, so assume key up.
	
	// @note : The only provider of external events at the moment is UI Kit, and that has a Press Cancelled callback we are using to clean up the state
	// when the app goes into the background or any other unexpected acction in the middle of a press happened, so Key Up is safe to assume. But if this API is started to being use
	// in macOS it might need a specific way to handle it.

	if (!InDeferredEvent.GCKeyCode.IsSet() || !KeyboardInput || bIsKeyboardInhibited)
	{
		return EKeyEvent::KeyUp;
	}

	GCControllerButtonInput* KeyInput = [KeyboardInput buttonForKeyCode: *InDeferredEvent.GCKeyCode];

	return KeyInput && KeyInput.pressed ? EKeyEvent::KeyDown : EKeyEvent::KeyUp;
}

void FAppleKeyboardController::UpdateModifierKeyState(bool& OutModifierKeyFlag, GCKeyCode ModifierKeyCode, const FDeferredEvent& InKeyEvent)
{
	if (InKeyEvent.GCKeyCode.IsSet() && *InKeyEvent.GCKeyCode == ModifierKeyCode)
	{
		OutModifierKeyFlag = InKeyEvent.KeyEventType == EKeyEvent::KeyDown;
	}
}

void FAppleKeyboardController::DispatchEvent(const FDeferredEvent& InDeferredEvent)
{
	UE_LOG(LogAppleController,
		   Verbose,
		   TEXT("[GC AppleKeyboardController %hs] KeyCode [%u] | Type [%s] | Is Repeat [%s]"),
		   __func__,
		   InDeferredEvent.TranslatedKeyCode,
		   InDeferredEvent.KeyEventType == EKeyEvent::KeyUp ? TEXT("UP") : TEXT("DOWN"),
		   InDeferredEvent.bIsRepeat ? TEXT("True") : TEXT("False"));
	
	ProcessModifierKeyEvent(InDeferredEvent);

	switch (InDeferredEvent.KeyEventType)
	{
		case EKeyEvent::KeyUp:
		{
			MessageHandler->OnKeyUp(InDeferredEvent.TranslatedKeyCode, InDeferredEvent.CharCode, false);
			break;
		}
		case EKeyEvent::KeyDown:
		{
			MessageHandler->OnKeyDown(InDeferredEvent.TranslatedKeyCode, InDeferredEvent.CharCode, InDeferredEvent.bIsRepeat);
			
			// Mimic how CMD is handled in MacApplication
			const bool IsCMDPressed = CurrentModifierKeys.bIsLeftCommandDown || CurrentModifierKeys.bIsRightCommandDown;
			if (!IsCMDPressed && IsPrintableChar((TCHAR)InDeferredEvent.CharCode))
			{
				MessageHandler->OnKeyChar((TCHAR) InDeferredEvent.CharCode, InDeferredEvent.bIsRepeat);
			}
			break;
		}
	case EKeyEvent::Invalid:
	default:
		ensure(false);
		break;
	}
}

void FAppleKeyboardController::UpdateEventTracking(const FDeferredEvent& InDeferredEvent, double CurrentTime)
{
	switch (InDeferredEvent.KeyEventType)
	{
		case EKeyEvent::KeyUp:
		{
			CurrentlyPressedKeyStates.Remove(InDeferredEvent.TranslatedKeyCode);
			break;
		}
		case EKeyEvent::KeyDown:
		{
			FDeferredEvent PressedKeyEventCopy = InDeferredEvent;
			PressedKeyEventCopy.LastRepeatTime = CurrentTime;
			CurrentlyPressedKeyStates.Add(InDeferredEvent.TranslatedKeyCode, PressedKeyEventCopy);
			break;
		}
	case EKeyEvent::Invalid:
	default:
		ensure(false);
		break;
	}
}

void FAppleKeyboardController::UpdateAndDispatchRepeatEvents()
{
	if (bIsKeyboardInhibited)
	{
		return;
	}

	const double CurrentTime = FPlatformTime::Seconds();
	
	bool bForceStateUpdate = bNeedUpdatePressedKeyState.exchange(false);
	
	// Force state update is used to double-check what is the actual state of a key in case it changed while the app was in the background
	// If it was unpressed we need to remove it from the current pressed key list, and dispatch the key up event
	TArray<FDeferredEvent, TInlineAllocator<32>> KeysUnpressedOutsideNormalLoop;

	for (TPair<uint32, FDeferredEvent>& PressedKeyEventWithId : CurrentlyPressedKeyStates)
	{
		double ElapsedTime = CurrentTime - PressedKeyEventWithId.Value.LastRepeatTime;
	
		// TODO : These are usually system settings. Find a way to read them that works in macOS and iOS
		constexpr double InitialRepeatDelay = 0.7;
		constexpr double RepeatInterval = 0.4;
	
		const double DesiredRepeatInterval = FMath::IsNearlyZero(PressedKeyEventWithId.Value.LastRepeatTime) ? InitialRepeatDelay : RepeatInterval;
		if (ElapsedTime > DesiredRepeatInterval)
		{
			PressedKeyEventWithId.Value.bIsRepeat = true;
			PressedKeyEventWithId.Value.LastRepeatTime = CurrentTime;
			DispatchEvent(PressedKeyEventWithId.Value);
		}
		
		if (bForceStateUpdate)
		{
			EKeyEvent CurrentKeyState = GetUpdatedKeyStateForKey(PressedKeyEventWithId.Value);
			
			if (CurrentKeyState == EKeyEvent::KeyUp)
			{
				FDeferredEvent KeyEventCopy = PressedKeyEventWithId.Value;
				KeyEventCopy.KeyEventType = CurrentKeyState;
				KeysUnpressedOutsideNormalLoop.Emplace(KeyEventCopy);
			}
		}
	}
	
	for (const FDeferredEvent& UnpressedKeyEvent : KeysUnpressedOutsideNormalLoop)
	{
		DispatchEvent(UnpressedKeyEvent);
		CurrentlyPressedKeyStates.Remove(UnpressedKeyEvent.TranslatedKeyCode);
	}
}

void FAppleKeyboardController::HandleKeyboardConnected() 
{
	UE_LOG(LogAppleController, Verbose, TEXT("[GC AppleKeyboardController %hs] Handling Keyboard Connection "), __func__);

	GCKeyboardInput* KeyboardInput = GCKeyboard.coalescedKeyboard ? GCKeyboard.coalescedKeyboard.keyboardInput : nullptr;
	
	if (ensure(KeyboardInput))
	{

		KeyboardInput.keyChangedHandler = ^(GCKeyboardInput* keyboard, GCDeviceButtonInput* key, GCKeyCode keyCode, BOOL pressed)
		{
			this->HandleKeyChangeEvent(keyCode, pressed); 
		};
		
		OnAvailabilityChanged().Broadcast();

		bHandledKeyboardConnection = true;
	}
}

void FAppleKeyboardController::HandleKeyboardDisconnected() 
{ 
	UE_LOG(LogAppleController, Verbose, TEXT("[GC AppleKeyboardController %hs] Handling Keyboard Disconnection "), __func__);

	OnAvailabilityChanged().Broadcast();
	
	if (!GCKeyboard.coalescedKeyboard)
	{
		ForceUpdatePressedKeysState();
	}
	
	bHandledKeyboardConnection = false;
}

void FAppleKeyboardController::ForceUpdatePressedKeysState() 
{ 	
	// This is called in the OS main thread, but we want to update the data in the Game Thread
	bNeedUpdatePressedKeyState = true;
}

void FAppleKeyboardController::SetInhibited(bool bNewIsInhibited) 
{ 
	if (bIsKeyboardInhibited != bNewIsInhibited)
	{
		bIsKeyboardInhibited = bNewIsInhibited;
		
		ForceUpdatePressedKeysState();
	}
}

bool FAppleKeyboardController::IsAnyKeyboardConnected() const 
{ 
	if (@available(macOS 11.0, iOS 14.0, tvOS 14.0, *))
	{
		return Apple::Cvars::bEnableGCKeyboardSupport && GCKeyboard.coalescedKeyboard != nullptr;
	}
	else
	{
		return false;
	}
}
