// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "GenericPlatform/GenericApplicationMessageHandler.h"
#include "Math/Color.h"

struct FForceFeedbackValues;
enum class FForceFeedbackChannelType;
struct FInputDeviceProperty;

/**
 * Selects the thread that calls the polled methods of an IInputDevice: Tick(), SendPlatformInputEvents()
 * and SendControllerEvents(). The game thread always calls the output methods (SetChannelValue,
 * SetChannelValues, SetLightColor, SetDeviceProperty, haptics), whatever the affinity.
 */
enum class EInputDeviceThreadAffinity : uint8
{
	/** Device must be ticked by the game thread. Safe for all legacy and Win32 message-pump devices. */
	GameThreadOnly,

	/**
	 * The dedicated input thread can tick the device. The polled methods must be thread-safe. They must
	 * not take a lock that the game thread holds while it joins the input thread.
	 */
	InputThreadSafe,
};

/**
 * Input device interface.
 * Useful for plugins/modules to support custom external input devices.
 */
class IInputDevice
{
public:
	virtual ~IInputDevice() = default;

	/** Tick the interface (e.g. check for new controllers) */
	virtual void Tick( float DeltaTime ) = 0;

	/** Poll for controller state and send events if needed */
	virtual void SendControllerEvents() = 0;

	/**
	 * Emit "platform-layer" input events. This is input that must reach Slate regardless of modal-window /
	 * focus / intra-frame-debug state (i.e. dispatched on the Platform channel, unguarded, like
	 * keyboard/mouse), as opposed to SendControllerEvents() which is gamepad input gated behind
	 * FSlateApplication::PollGameDeviceState's modal/focus/debug guard.
	 */
	virtual void SendPlatformInputEvents() {}

	/**
	 * Returns the thread affinity of this device: the thread that can call the polled methods. 
	 */
	virtual EInputDeviceThreadAffinity GetThreadAffinity() const { return EInputDeviceThreadAffinity::GameThreadOnly; }

	/** Set which MessageHandler will get the events from SendControllerEvents. */
	virtual void SetMessageHandler( const TSharedRef< FGenericApplicationMessageHandler >& InMessageHandler ) = 0;

	/** Exec handler to allow console commands to be passed through for debugging */
    virtual bool Exec( UWorld* InWorld, const TCHAR* Cmd, FOutputDevice& Ar ) = 0;

	/**
	 * Force Feedback pass through functions
	 */
	virtual void SetChannelValue (int32 ControllerId, FForceFeedbackChannelType ChannelType, float Value) = 0;
	virtual void SetChannelValues (int32 ControllerId, const FForceFeedbackValues &values) = 0;
	virtual bool SupportsForceFeedback(int32 ControllerId) { return true; }

	/**
	 * Pass though functions for light color
	 */
	virtual void SetLightColor(int32 ControllerId, FColor Color) { };
	virtual void ResetLightColor(int32 ControllerId) { };

	/**
	* Sets a property for a given controller id.
	* Will be ignored for devices which don't support the property.
	*
	* @param ControllerId the id of the controller whose property is to be applied
	* @param Property Base class pointer to property that will be applied
	*/
	virtual void SetDeviceProperty(int32 ControllerId, const FInputDeviceProperty* Property) {}

	/** If this device supports a haptic interface, implement this, and inherit the IHapticDevice interface */
	virtual class IHapticDevice* GetHapticDevice()
	{
		return nullptr;
	}

	virtual bool IsGamepadAttached() const
	{
		return false;
	}

	/** @return true if this device currently has a physical keyboard attached. Polled by GenericApplication::IsKeyboardAttached(). */
	virtual bool IsKeyboardAttached() const
	{
		return false;
	}
};

