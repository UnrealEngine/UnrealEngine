// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GenericPlatform/GenericApplicationMessageHandler.h"
#include "Templates/SharedPointer.h"
#include <atomic>

#include "Containers/SpscQueue.h"

#if PLATFORM_MAC
#include "Mac/MacSystemIncludes.h"
#endif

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
	
	bool IsAnyMouseConnected() const;
	
	DECLARE_MULTICAST_DELEGATE(FAvailabilityChanged)

	/**
	 * Delegate that is executed if a mouse  is connected or disconnected
	 */
	FAvailabilityChanged& OnAvailabilityChanged()
	{
		return AvailabilityChangedDelegate;
	}
	
	DECLARE_MULTICAST_DELEGATE_OneParam(FMouseMovementDispatched, FIntVector2)

	/**
	 * Delegate that is executed every time a movement event is processed in the game thread
	 */
	FMouseMovementDispatched& OnMovementDispatched()
	{
		return MovementDispatchedDelegate;
	}

protected:
	
	FAvailabilityChanged AvailabilityChangedDelegate;
	FMouseMovementDispatched MovementDispatchedDelegate;
	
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
		
		/** The UE API only takes integer values. This property accumulates fractional delta (if any) to be consumed in the next iteration*/
		FVector2D PendingDeltaXY = FVector2D::ZeroVector;
	};
	
	FMouseMovementState CurrentMovementState;

	TSpscQueue<FDeferredKeyEvent> DeferredKeyEvents;
	TSharedRef<FGenericApplicationMessageHandler> MessageHandler;
	
	bool bIsInitialized = false;
	
	id ConnectedEventObserverID = nil;
	id DisconnectedEventObserverID = nil;
};
