// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "GenericPlatform/GenericApplicationMessageHandler.h"
#include "GenericPlatform/GenericPlatformInputEvent.h"
#include "Math/Vector2D.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"

class GenericApplication;

/**
 * Receives raw input events from a recording source (this wrapper, or the
 * input-thread pipeline consumers). Implemented by FInputReplayRecorder.
 */
class IInputReplayRawEventSink
{
public:
	virtual void RecordRawInputEvent(const FGenericPlatformInputEvent& Event, const TOptional<FVector2D>& CursorSnapshot) = 0;

protected:
	virtual ~IInputReplayRawEventSink() = default;
};

/**
 * RAII scope marking the current game-thread call stack as replay injection.
 * The recording wrapper uses it to tell injected events apart from real
 * hardware input, so "consume real input" playback swallows the hardware
 * without eating its own injected events.
 */
class FInputReplayInjectionScope
{
public:
	FInputReplayInjectionScope();
	~FInputReplayInjectionScope();

	FInputReplayInjectionScope(const FInputReplayInjectionScope&) = delete;
	FInputReplayInjectionScope& operator=(const FInputReplayInjectionScope&) = delete;

	static bool IsInjecting();

private:
	bool bPreviousValue;
};

/**
 * Pass-through FGenericApplicationMessageHandler used when the dedicated input
 * thread is NOT running: with no FMultiThreadedInputMessageHandler installed,
 * input dispatches synchronously from the platform layer straight into Slate,
 * so the only place to observe it is a wrapper around the installed handler.
 *
 * Overrides the same input surface as FMultiThreadedInputMessageHandler (so
 * legacy-overload remapping in the base class behaves identically), converts
 * each call into the pipeline's own FGenericPlatformInputEvent record, hands
 * it to the sink, then forwards to the wrapped handler. Every non-input
 * virtual forwards unconditionally - installing this wrapper must be
 * behavior-neutral for the application.
 *
 * Two owners install this wrapper: FInputReplayRecorder as its direct-mode
 * recording source, and FInputReplayService as a separate consume-only instance
 * for exclusive playback (when no recorder wrapper exists to reuse). Each
 * brackets its SetMessageHandler swap in FInputThread::FScopedSuspend and only
 * restores the inner handler after verifying the wrapper is still the installed
 * handler (the input-thread reconciler can swap handlers underneath us; it
 * re-installs on top of the handler it captured at startup, dropping this
 * wrapper, which is safe as long as the stranded wrapper is left sink-less AND
 * consume-cleared - only then is it a pure pass-through).
 */
class FInputReplayRecordingMessageHandler final : public FGenericApplicationMessageHandler
{
public:
	FInputReplayRecordingMessageHandler(const TSharedRef<FGenericApplicationMessageHandler>& InInnerHandler, const TWeakPtr<GenericApplication>& InApplication);

	const TSharedRef<FGenericApplicationMessageHandler>& GetInnerHandler() const
	{
		return InnerHandler;
	}

	/**
	 * Detach (or attach) the recording sink. With no sink AND consume-real-input
	 * off, the wrapper is a pure pass-through, safe to leave stranded in a chain
	 * we can no longer unwind. It is NOT inert while consume-real-input is on: it
	 * still swallows real hardware, so a wrapper being stranded must also have
	 * consume cleared (SetConsumeRealInput(false)) or it becomes an input black hole.
	 */
	void SetSink(IInputReplayRawEventSink* InSink)
	{
		Sink = InSink;
	}

	/**
	 * When enabled, real hardware input is swallowed (neither recorded nor
	 * forwarded); events dispatched inside an FInputReplayInjectionScope still
	 * pass through. Used for exclusive playback.
	 */
	void SetConsumeRealInput(bool bInConsume)
	{
		bConsumeRealInput = bInConsume;
	}

	// Keyboard
	virtual bool OnKeyChar(const TCHAR Character, const bool IsRepeat) override;
	virtual bool OnKeyDown(const int32 KeyCode, const uint32 CharacterCode, const bool IsRepeat) override;
	virtual bool OnKeyUp(const int32 KeyCode, const uint32 CharacterCode, const bool IsRepeat) override;

	// Mouse
	virtual bool OnMouseDown(const TSharedPtr<FGenericWindow>& Window, const EMouseButtons::Type Button) override;
	virtual bool OnMouseDown(const TSharedPtr<FGenericWindow>& Window, const EMouseButtons::Type Button, const FVector2D CursorPos) override;
	virtual bool OnMouseUp(const EMouseButtons::Type Button) override;
	virtual bool OnMouseUp(const EMouseButtons::Type Button, const FVector2D CursorPos) override;
	virtual bool OnMouseDoubleClick(const TSharedPtr<FGenericWindow>& Window, const EMouseButtons::Type Button) override;
	virtual bool OnMouseDoubleClick(const TSharedPtr<FGenericWindow>& Window, const EMouseButtons::Type Button, const FVector2D CursorPos) override;
	virtual bool OnMouseWheel(const float Delta) override;
	virtual bool OnMouseWheel(const float Delta, const FVector2D CursorPos) override;
	virtual bool OnMouseMove() override;
	virtual bool OnRawMouseMove(const int32 X, const int32 Y) override;
	virtual bool OnCursorSet() override;

	// Controller
	virtual bool OnControllerAnalog(FGamepadKeyNames::Type KeyName, FPlatformUserId PlatformUserId, FInputDeviceId InputDeviceId, float AnalogValue) override;
	virtual bool OnControllerButtonPressed(FGamepadKeyNames::Type KeyName, FPlatformUserId PlatformUserId, FInputDeviceId InputDeviceId, bool IsRepeat) override;
	virtual bool OnControllerButtonReleased(FGamepadKeyNames::Type KeyName, FPlatformUserId PlatformUserId, FInputDeviceId InputDeviceId, bool IsRepeat) override;

	// Gestures
	virtual void OnBeginGesture() override;
	virtual bool OnTouchGesture(EGestureEvent GestureType, const FVector2D& Delta, float WheelDelta, bool bIsDirectionInvertedFromDevice) override;
	virtual void OnEndGesture() override;
	virtual bool OnNativeGestureBegin(EGestureEvent GestureType, const FVector2D& Delta, float Value, bool bIsDirectionInvertedFromDevice, FPlatformUserId PlatformUserId, FInputDeviceId DeviceId) override;
	virtual bool OnNativeGestureUpdate(EGestureEvent GestureType, const FVector2D& Delta, float Value, bool bIsDirectionInvertedFromDevice, FPlatformUserId PlatformUserId, FInputDeviceId DeviceId) override;
	virtual bool OnNativeGestureEnd(EGestureEvent GestureType, const FVector2D& Delta, float Value, bool bIsDirectionInvertedFromDevice, FPlatformUserId PlatformUserId, FInputDeviceId DeviceId) override;

	// Touch
	virtual bool OnTouchStarted(const TSharedPtr<FGenericWindow>& Window, const FVector2D& Location, float Force, int32 TouchIndex, FPlatformUserId PlatformUserId, FInputDeviceId DeviceId) override;
	virtual bool OnTouchMoved(const FVector2D& Location, float Force, int32 TouchIndex, FPlatformUserId PlatformUserId, FInputDeviceId DeviceID) override;
	virtual bool OnTouchEnded(const FVector2D& Location, int32 TouchIndex, FPlatformUserId PlatformUserId, FInputDeviceId DeviceID) override;
	virtual bool OnTouchForceChanged(const FVector2D& Location, float Force, int32 TouchIndex, FPlatformUserId PlatformUserId, FInputDeviceId DeviceID) override;
	virtual bool OnTouchFirstMove(const FVector2D& Location, float Force, int32 TouchIndex, FPlatformUserId PlatformUserId, FInputDeviceId DeviceID) override;

	// Motion
	virtual bool OnMotionDetected(const FVector& Tilt, const FVector& RotationRate, const FVector& Gravity, const FVector& Acceleration, FPlatformUserId PlatformUserId, FInputDeviceId InputDeviceId) override;

	// Query / passthrough
	virtual bool ShouldProcessUserInputMessages(const TSharedPtr<FGenericWindow>& PlatformWindow) const override;
	virtual bool ShouldUsePlatformUserId() const override;
	virtual void ShouldSimulateGesture(EGestureEvent Gesture, bool bEnable) override;
	virtual void OnInputLanguageChanged() override;

	// Window / system passthrough
	virtual bool OnSizeChanged(const TSharedRef<FGenericWindow>& Window, const int32 Width, const int32 Height, bool bWasMinimized = false) override;
	virtual void OnOSPaint(const TSharedRef<FGenericWindow>& Window) override;
	virtual FWindowSizeLimits GetSizeLimitsForWindow(const TSharedRef<FGenericWindow>& Window) const override;
	virtual void OnResizingWindow(const TSharedRef<FGenericWindow>& Window) override;
	virtual bool BeginReshapingWindow(const TSharedRef<FGenericWindow>& Window) override;
	virtual void FinishedReshapingWindow(const TSharedRef<FGenericWindow>& Window) override;
	virtual void HandleDPIScaleChanged(const TSharedRef<FGenericWindow>& Window) override;
	virtual void SignalSystemDPIChanged(const TSharedRef<FGenericWindow>& Window) override;
	virtual void OnRegularWindowMovedOrResized(const TSharedRef<FGenericWindow>& Window) override;
	virtual void OnMovedWindow(const TSharedRef<FGenericWindow>& Window, const int32 X, const int32 Y) override;
	virtual bool OnWindowActivationChanged(const TSharedRef<FGenericWindow>& Window, const EWindowActivation ActivationType) override;
	virtual bool OnApplicationActivationChanged(const bool IsActive) override;
	virtual bool OnConvertibleLaptopModeChanged() override;
	virtual EWindowZone::Type GetWindowZoneForPoint(const TSharedRef<FGenericWindow>& Window, const int32 X, const int32 Y) override;
	virtual void OnWindowClose(const TSharedRef<FGenericWindow>& Window) override;
	virtual EDropEffect::Type OnDragEnterText(const TSharedRef<FGenericWindow>& Window, const FString& Text) override;
	virtual EDropEffect::Type OnDragEnterFiles(const TSharedRef<FGenericWindow>& Window, const TArray<FString>& Files) override;
	virtual EDropEffect::Type OnDragEnterExternal(const TSharedRef<FGenericWindow>& Window, const FString& Text, const TArray<FString>& Files) override;
	virtual EDropEffect::Type OnDragOver(const TSharedPtr<FGenericWindow>& Window) override;
	virtual void OnDragLeave(const TSharedPtr<FGenericWindow>& Window) override;
	virtual EDropEffect::Type OnDragDrop(const TSharedPtr<FGenericWindow>& Window) override;
	virtual bool OnWindowAction(const TSharedRef<FGenericWindow>& Window, const EWindowAction::Type InActionType) override;
	virtual void SetCursorPos(const FVector2D& MouseCoordinate) override;

private:
	/** True when this real-hardware event should be swallowed instead of recorded + forwarded. */
	bool ShouldConsumeThisEvent() const;

	/** Stamp timestamp + producer channel and hand the payload to the sink. */
	void Record(FInputEventPayload&& Payload, const TOptional<FVector2D>& CursorSnapshot = TOptional<FVector2D>());

	/** Current OS cursor position, for events whose payload carries no position. */
	TOptional<FVector2D> SampleCursorPosition() const;

	TSharedRef<FGenericApplicationMessageHandler> InnerHandler;

	TWeakPtr<GenericApplication> Application;

	IInputReplayRawEventSink* Sink = nullptr;

	bool bConsumeRealInput = false;
};
