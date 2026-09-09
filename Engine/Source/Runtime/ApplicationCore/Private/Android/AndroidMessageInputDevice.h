// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GenericPlatform/GenericApplicationMessageHandler.h"
#include "IInputDevice.h"

#include "Android/AndroidInputInterface.h"

/**
 * Native Android input device. It drains the input that the JNI producers queue on the event thread
 * (the static stacks of FAndroidInputInterface) and dispatches it through the message handler.
 *
 * Dispatch uses both input pump channels:
 *  - SendPlatformInputEvents(): touch, deferred keyboard messages, mouse and native gestures. This is
 *    the Platform lane. It reaches Slate in any modal or focus state, like Windows keyboard and mouse.
 *    Touch, keys and gestures must share a lane: gesture output must stay in order with the touches
 *    that produced it, and virtual-keyboard messages must stay in order with their touches.
 *  - SendControllerEvents(): the gamepad state diff and the motion events. This is the Game lane. The
 *    pump discards it during modal windows and when the app has no focus, like other gamepad sources.
 *
 * FAndroidApplication creates this device and registers it as an external input device.
 */
class FAndroidMessageInputDevice : public IInputDevice
{
public:
	static TSharedRef<FAndroidMessageInputDevice> Create(const TSharedRef<FGenericApplicationMessageHandler>& InMessageHandler);

	virtual ~FAndroidMessageInputDevice() override = default;

	//~ Begin IInputDevice interface
	virtual void Tick(float DeltaTime) override {}
	virtual void SendControllerEvents() override;
	virtual void SendPlatformInputEvents() override;
	virtual void SetMessageHandler(const TSharedRef<FGenericApplicationMessageHandler>& InMessageHandler) override;
	virtual bool Exec(UWorld* InWorld, const TCHAR* Cmd, FOutputDevice& Ar) override { return false; }
	virtual void SetChannelValue(int32 ControllerId, FForceFeedbackChannelType ChannelType, float Value) override {}
	virtual void SetChannelValues(int32 ControllerId, const FForceFeedbackValues& Values) override {}

	/**
	 * FAndroidInputInterface owns vibration (the device motor and the controller motors) and updates it
	 * on the game thread. This returns false so that its ForEachInputDevice force-feedback routing does
	 * not treat this device as a feedback sink and silence the motors.
	 */
	virtual bool SupportsForceFeedback(int32 ControllerId) override { return false; }

	virtual EInputDeviceThreadAffinity GetThreadAffinity() const override { return ThreadAffinity; }
	//~ End IInputDevice interface

private:
	explicit FAndroidMessageInputDevice(const TSharedRef<FGenericApplicationMessageHandler>& InMessageHandler);

	// The dispatch helpers below run under FAndroidInputInterface::TouchInputCriticalSection, on the
	// thread that polls the device (see the InputThreadSafe contract in IInputDevice.h).
	void DispatchTouchEvents();
	void DispatchGamepadEvents();
	void DispatchMotionEvents();
	void DispatchMouseEvents();
	void DispatchKeyEvents();

	/** Process queued gesture events through the OnNativeGesture* message handler API. */
	void ProcessGestures(const TArray<GestureInput>& InGestureInputStack);

	/** A discrete-gesture release that waits until Enhanced Input evaluates the press (see ProcessGestures). */
	struct FPendingGestureRelease
	{
		GestureInput Release;

		/** The first GFrameCounter value at which this release can dispatch. */
		uint64 EarliestDispatchFrame = 0;
	};

	/**
	 * The handler that receives the dispatched events. Only SetMessageHandler changes it, and the input
	 * pipeline calls that with the input thread stopped (the proxy installs before the thread starts and
	 * uninstalls after it joins). A plain assignment is therefore safe.
	 */
	TSharedRef<FGenericApplicationMessageHandler> MessageHandler;

	/** Deferred discrete-gesture releases. Guarded by FAndroidInputInterface::TouchInputCriticalSection. */
	TArray<FPendingGestureRelease> PendingDiscreteGestureReleases;

	/**
	 * Read once from Android.Input.InputThreadSafe in the constructor and never changed. The pump reads
	 * the affinity on every poll from both threads, so a change at run time could poll a frame twice or
	 * not at all.
	 */
	const EInputDeviceThreadAffinity ThreadAffinity;
};
