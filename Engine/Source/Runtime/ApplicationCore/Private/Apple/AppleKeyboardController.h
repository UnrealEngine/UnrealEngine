// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/SpscQueue.h"
#include "GenericPlatform/GenericApplication.h"

#include "Templates/SharedPointer.h"

#import <GameController/GCKeyCodes.h>

class FGenericApplicationMessageHandler;

/**
 * Class that intercepts, queues and forwards keyboard events from GCKeyboard to UE's input system 
 */
class FAppleKeyboardController
{
public:
	explicit FAppleKeyboardController(const TSharedRef<FGenericApplicationMessageHandler>& InMessageHandler);
	~FAppleKeyboardController();

	/**
	 * Sets the message handler to which any input even will be forwarded to
	 * @param InMessageHandler New Message handler instance
	 */
	void SetMessageHandler(const TSharedRef<FGenericApplicationMessageHandler>& InMessageHandler);
	
	/** Process and dispatches all queued key events to UE's input system*/
	void SendControllerEvents();
	
	/** Returns the current state of all modifier keys */
	FModifierKeysState GetModifierKeys() const;
	
	DECLARE_DELEGATE_RetVal_OneParam(uint32, FKeyCodeTranslator, uint32);
	
	/**
	 * Sets an external callback that will perform any key code translation from GC Keycodes to an ASCII character if needed.
	 * @param InExternalTranslatorDelegate Callback that performs the transaltion
	 */
	void SetGCKeyCodeToCharTranslator(const FKeyCodeTranslator& InExternalTranslatorDelegate);
	
	/**
	 * Sets an external callback that will perform any key code translation from GC Keycodes to other keycode format if needed
	 * @param InExternalTranslatorDelegate Callback that performs the transaltion
	 */
	void SetGCKeyCodeToPlatformCodeTranslator(const FKeyCodeTranslator& InExternalTranslatorDelegate);

	/**
	 * Sets a flag to make sure in the next update look any currently key tracked as being pressed, re-queries the pressed state from the GCKeyboard API
	 */
	void ForceUpdatePressedKeysState();

	/**
	 * If set to true, keyboard input from GCKeyboard will be ignored 
	 * @param bNewIsInhibited new inhibited state
	 */
	void SetInhibited(bool bNewIsInhibited);

	/** Returns true if we are ignoring GC Keyboard inputs */
	bool IsInhibited() const
	{
		return bIsKeyboardInhibited;
	}

	/** Returns true if any physical keyboard is connected */
	bool IsAnyKeyboardConnected() const;
	
	DECLARE_MULTICAST_DELEGATE(FKeyboardAvailabilityChanged)

	/**
	 * Delegate that is executed if a keyboard is connected or disconnected
	 */
	FKeyboardAvailabilityChanged& OnAvailabilityChanged()
	{
		return AvailabilityChangedDelegate;
	}

protected:
	
	FKeyboardAvailabilityChanged AvailabilityChangedDelegate;
	
	FKeyCodeTranslator KeyCodeToPlatformCodeTranslator;
	FKeyCodeTranslator KeyCodeToCharTranslator;

	TSharedRef<FGenericApplicationMessageHandler> MessageHandler;
	
	enum class EKeyEvent : uint8
	{
		Invalid,
		KeyUp,
		KeyDown
	};

	struct FDeferredEvent
	{
		EKeyEvent KeyEventType = EKeyEvent::Invalid;
		uint32 GCKeyCode = 0;
		uint32 TranslatedKeyCode = 0;
		uint32 CharCode = 0;
		bool bIsRepeat = false;
		double LastRepeatTime = 0.0;
	};
	
	struct FInternalModifierKeyState
	{
		bool bIsLeftShiftDown = false;
		bool bIsRightShiftDown = false;
		bool bIsLeftControlDown = false;
		bool bIsRightControlDown = false;
		bool bIsLeftAltDown = false;
		bool bIsRightAltDown = false;
		bool bIsLeftCommandDown = false;
		bool bIsRightCommandDown = false;
		bool bAreCapsLocked = false;
		
		FModifierKeysState ToUEModifierKeyStates() const
		{
			return FModifierKeysState(bIsLeftShiftDown, bIsRightShiftDown, bIsLeftControlDown, bIsRightControlDown, bIsLeftAltDown, bIsRightAltDown, bIsLeftCommandDown, bIsRightCommandDown, bAreCapsLocked);
		}
	};
	
	void HandleKeyboardConnected();
	void HandleKeyboardDisconnected();
	void HandleKeyChangeEvent(GCKeyCode keyCode, BOOL pressed);
	
	EKeyEvent GetUpdatedKeyStateForKey(GCKeyCode KeyCode);
	
	void UpdateModifierKeyState(bool& OutModifierKeyFlag, GCKeyCode ModifierKeyCode, const FDeferredEvent& InKeyEvent);
	
	void ProcessModifierKeyEvent(const FDeferredEvent& InDeferredEvent);
	void DispatchEvent(const FDeferredEvent& InDeferredEvent);
	void UpdateAndDispatchRepeatEvents();
	void UpdateEventTracking(const FDeferredEvent& InDeferredEvent, double CurrentTime);
	
	bool IsPrintableKey(uint32 KeyCode) const;
	
	void RegisterNonPrintableKeys();

	FInternalModifierKeyState CurrentModifierKeys;
	
	bool bHandledKeyboardConnection = false;
	
	TMap<uint32, FDeferredEvent> CurrentlyPressedKeyStates;
	
	TSpscQueue<FDeferredEvent> DeferredKeyEvents;
	
	std::atomic<bool> bNeedUpdatePressedKeyState = false;
	std::atomic<bool> bIsKeyboardInhibited = false;

	bool bIsInitialized = false;
	
	id ConnectedEventObserverID = nil;
	id DisconnectedEventObserverID = nil;
	
	TSet<uint32> NonPrintableKeys;
};
