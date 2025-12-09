// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GenericPlatform/GenericApplicationMessageHandler.h"
#include "Templates/SharedPointer.h"
#include <atomic>

#include "Containers/SpscQueue.h"

#import "GameController/GCMouse.h"

/**
 * Class that intercepts, queues and dispatches GCMouse events to UE's input system
 */
class FAppleMouseController
{
public:
	explicit FAppleMouseController(const TSharedRef<FGenericApplicationMessageHandler>& InMessageHandler);
	
	~FAppleMouseController();
	
	/**
	 * Sets the message handler to which any input even will be forwarded to
	 * @param InMessageHandler New Message handler instance
	 */
	void SetMessageHandler(const TSharedRef<FGenericApplicationMessageHandler>& InMessageHandler);
	
	/** Process and dispatches all queued key events to UE's input system */
	void SendControllerEvents();

protected:
	
	enum class EKeyEventType
	{
		Invalid,
		Up,
		Down
	};
	
	struct FDeferredKeyEvent
	{
		EKeyEventType Type = EKeyEventType::Invalid;
		EMouseButtons::Type ButtonID;
	};

	void DispatchMovementUpdates();
	void DispatchKeyUpdates();
	void DispatchKeyUpdate(const FDeferredKeyEvent& Event);
	
	void HandleMouseConnected(GCMouse* Mouse);
	void HandleMouseDisconnected();
	void HandleKeyEvent(bool bIsPressed, EMouseButtons::Type Button);
	
	struct FMouseMovementState
	{
		std::atomic<float> MouseDeltaX = 0.0f;
		std::atomic<float> MouseDeltaY = 0.0f;
		std::atomic<float> ScrollDelta = 0.0f;
	};
	
	FMouseMovementState CurrentMovementState;

	TSpscQueue<FDeferredKeyEvent> DeferredKeyEvents;
	TSharedRef<FGenericApplicationMessageHandler> MessageHandler;
	
	bool bIsInitialized = false;
	
	id ConnectedEventObserverID = nil;
	id DisconnectedEventObserverID = nil;
};
