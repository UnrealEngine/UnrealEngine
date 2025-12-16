// Copyright Epic Games, Inc. All Rights Reserved.

#include "AppleMouseController.h"

#include "AppleControllerInterface.h"
#include "Math/UnrealMathUtility.h"

#import "GameController/GCControllerButtonInput.h"
#import "GameController/GCDeviceCursor.h"
#import "GameController/GCMouseInput.h"

FAppleMouseController::FAppleMouseController(const TSharedRef<FGenericApplicationMessageHandler>& InMessageHandler) : MessageHandler(InMessageHandler)
{
	if (@available(macOS 11.0, iOS 14.0, *))
	{
		ConnectedEventObserverID = [[NSNotificationCenter defaultCenter] addObserverForName:GCMouseDidConnectNotification 
																		object:nil
																		queue:[NSOperationQueue mainQueue]
																		usingBlock:^(NSNotification* Notification) { HandleMouseConnected((GCMouse *) Notification.object); }];
		
		DisconnectedEventObserverID = [[NSNotificationCenter defaultCenter] addObserverForName:GCMouseDidDisconnectNotification
																			object:nil 
																			queue:[NSOperationQueue mainQueue]
																			usingBlock:^(NSNotification* Notification) { HandleMouseDisconnected(); }];
		
		for (GCMouse* ConnectedMouse in GCMouse.mice)
		{
			HandleMouseConnected(ConnectedMouse);
		}
		
		bIsInitialized = true;
	}
	else
	{
		UE_LOG(LogAppleController, Warning, TEXT("GCMouse API is not available in the current OS version. Physical mouse support via FAppleMouseController will not be available."));	
	}
}

FAppleMouseController::~FAppleMouseController()
{
	if (@available(macOS 11.0, iOS 14.0, *))
	{
		if (ConnectedEventObserverID)
		{
			[[NSNotificationCenter defaultCenter] removeObserver:ConnectedEventObserverID];
		}
		
		if (DisconnectedEventObserverID)
		{
			[[NSNotificationCenter defaultCenter] removeObserver:DisconnectedEventObserverID];
		}
		

		for (GCMouse* ConnectedMouse in GCMouse.mice)
		{
			GCMouseInput* MouseInput = ConnectedMouse ? ConnectedMouse.mouseInput : nullptr;
			
			if (MouseInput)
			{
				MouseInput.mouseMovedHandler = nil;
				MouseInput.scroll.valueChangedHandler = nil;
				MouseInput.leftButton.pressedChangedHandler = nil;
				MouseInput.rightButton.pressedChangedHandler = nil;
				MouseInput.middleButton.pressedChangedHandler = nil;
				
				constexpr uint64 MaxAuxButtonIndex = EMouseButtons::Type::Invalid - EMouseButtons::Type::Thumb01;
				const uint64 CurrentMaxAuxButtonIndex = MaxAuxButtonIndex > MouseInput.auxiliaryButtons.count ? MouseInput.auxiliaryButtons.count : MaxAuxButtonIndex;

				for (uint64 AuxButtonIndex = 0; AuxButtonIndex < CurrentMaxAuxButtonIndex; AuxButtonIndex++)
				{
					MouseInput.auxiliaryButtons[AuxButtonIndex].pressedChangedHandler = nil;
				}
			}
		}
	}
}

void FAppleMouseController::HandleMouseConnected(GCMouse* Mouse)
{
	UE_LOG(LogAppleController, Log, TEXT("[%hs] Handling physical mouse connection..."), __func__);
	
	GCMouseInput* MouseInput = Mouse ? Mouse.mouseInput : nullptr;
	
	if (ensure(MouseInput))
	{
		MouseInput.mouseMovedHandler = ^(GCMouseInput * mouse, float deltaX, float deltaY)
		{
			CurrentMovementState.MouseDeltaX += deltaX;
			CurrentMovementState.MouseDeltaY -= deltaY;
		};
		
		MouseInput.scroll.valueChangedHandler = ^(GCControllerDirectionPad* dpad, float xValue, float yValue) 
		{
			CurrentMovementState.ScrollDelta += yValue;
		};
		
		MouseInput.leftButton.pressedChangedHandler = ^(GCControllerButtonInput* eventButton, float value, BOOL pressed) 
		{
			HandleKeyEvent(pressed, EMouseButtons::Type::Left);
		};

		MouseInput.rightButton.pressedChangedHandler = ^(GCControllerButtonInput* eventButton, float value, BOOL pressed) {
			HandleKeyEvent(pressed, EMouseButtons::Type::Right);
		};

		MouseInput.middleButton.pressedChangedHandler = ^(GCControllerButtonInput* eventButton, float value, BOOL pressed) 
		{
			HandleKeyEvent(pressed, EMouseButtons::Type::Middle);
		};
		
		constexpr uint64 MaxAuxButtonIndex = EMouseButtons::Type::Invalid - EMouseButtons::Type::Thumb01;
		const uint64 CurrentMaxAuxButtonIndex = MaxAuxButtonIndex > MouseInput.auxiliaryButtons.count ? MouseInput.auxiliaryButtons.count : MaxAuxButtonIndex;

		for (uint64 AuxButtonIndex = 0; AuxButtonIndex < CurrentMaxAuxButtonIndex; AuxButtonIndex++)
		{
			MouseInput.auxiliaryButtons[AuxButtonIndex].pressedChangedHandler = ^(GCControllerButtonInput* eventButton, float value, BOOL pressed) 
			{
				const EMouseButtons::Type TargetButton = static_cast<EMouseButtons::Type>(EMouseButtons::Type::Thumb01 + AuxButtonIndex);
				HandleKeyEvent(pressed, TargetButton);
			};
		}
	}
	
	AvailabilityChangedDelegate.Broadcast();
}

void FAppleMouseController::HandleKeyEvent(bool bIsPressed, EMouseButtons::Type Button)
{
	FDeferredKeyEvent KeyEvent;
	KeyEvent.ButtonID = Button;
	KeyEvent.Type = bIsPressed ? EKeyEventType::Down : EKeyEventType::Up;
	DeferredKeyEvents.Enqueue(KeyEvent);
}

void FAppleMouseController::DispatchMovementUpdates()
{
	FVector2D RawMovementDelta(CurrentMovementState.MouseDeltaX.exchange(0.0f), CurrentMovementState.MouseDeltaY.exchange(0.0f));
	
	// UE API only takes integer values as that is the unity most usb mouses report, but some devices like trackpads can return fractional, subpixel, movement deltas
	// To no lose that fractional delta value, we store it in a pending delta property, and apply it in the next loop
	RawMovementDelta += CurrentMovementState.PendingDeltaXY;
	CurrentMovementState.PendingDeltaXY.X = FMath::Fractional(RawMovementDelta.X);
	CurrentMovementState.PendingDeltaXY.Y = FMath::Fractional(RawMovementDelta.Y);
	
	FIntVector2 MovementDelta(FMath::TruncToInt(RawMovementDelta.X), FMath::TruncToInt(RawMovementDelta.Y));
	
	MessageHandler->OnRawMouseMove(MovementDelta.X, MovementDelta.Y);
	MessageHandler->OnMouseMove();
	MessageHandler->OnCursorSet();
	MessageHandler->OnMouseWheel(CurrentMovementState.ScrollDelta.exchange(0.0f));
	
	MovementDispatchedDelegate.Broadcast(MovementDelta);
}

void FAppleMouseController::DispatchKeyUpdates()
{
	FDeferredKeyEvent DeferredEvent;
	while(DeferredKeyEvents.Dequeue(DeferredEvent))
	{
		DispatchKeyUpdate(DeferredEvent);
	}
}

void FAppleMouseController::DispatchKeyUpdate(const FDeferredKeyEvent& Event)
{
	switch (Event.Type) 
	{
		case EKeyEventType::Up:
			{
				MessageHandler->OnMouseUp(Event.ButtonID);
				break;
			}
		case EKeyEventType::Down:
			{
				MessageHandler->OnMouseDown(nullptr, Event.ButtonID);
				break;
			}
		case EKeyEventType::Invalid:
		default:
			ensure(false);
			break;
	}
}

void FAppleMouseController::HandleMouseDisconnected()
{
	AvailabilityChangedDelegate.Broadcast();

	UE_LOG(LogAppleController, Log, TEXT("[%hs] Handling physical mouse disconnection..."), __func__);
}

void FAppleMouseController::SetMessageHandler(const TSharedRef<FGenericApplicationMessageHandler>& InMessageHandler)
{
	MessageHandler = InMessageHandler;
}

void FAppleMouseController::SendControllerEvents()
{
	if (!bIsInitialized)
	{
		return;
	}

	DispatchMovementUpdates();
	DispatchKeyUpdates();
}

bool FAppleMouseController::IsAnyMouseConnected() const
{
	if (@available(macOS 11.0, iOS 14.0, *))
	{
		return GCMouse.mice.count > 0;
	}

	return false;
}
