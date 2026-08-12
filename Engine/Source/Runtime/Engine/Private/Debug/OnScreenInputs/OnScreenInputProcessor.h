// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#if !UE_BUILD_SHIPPING

#include "Framework/Application/IInputProcessor.h"
#include "InputCoreTypes.h"   // FKey — used by SetKeyPressed / StampDeviceActivity signatures

struct FOnScreenInputState;

/**
 * Event-driven capture layer for the OnScreenInputs debug overlay.
 *
 * Registered with FSlateApplication as an input pre-processor in the earliest
 * (Overlay) priority bucket so it observes input before any game/UI processor
 * can consume it.  This is a PURE OBSERVER: every Handle* override returns
 * false and never alters routing or consumes an event.  Some overrides
 * DELIBERATELY skip part of their recording: mouse-move fully early-outs on a
 * zero cursor delta; key-down ignores OS key-repeat; and mouse move/button
 * events inside the gamepad-stickiness window still update PressedKeys but do
 * NOT stamp LastKBMInputTime (so FAnalogCursor-synthesized events can't flip
 * the active-device panel).  Each case is documented at its call site.
 *
 * All callbacks arrive on the game thread, matching the widgets' read thread, so
 * the shared FOnScreenInputState needs no synchronization.
 *
 * The processor holds a NON-OWNING REFERENCE (FOnScreenInputState&) to state
 * owned by FOnScreenInputsManager; the manager guarantees the state outlives
 * the registered processor by unregistering this processor before destroying
 * the state.  The reference form makes the never-null / one-time-bound
 * contract enforceable by the type system.
 */
class FOnScreenInputProcessor : public IInputProcessor
{
public:
	explicit FOnScreenInputProcessor(FOnScreenInputState& InState);

	//~ Begin IInputProcessor interface
	virtual void Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor) override;
	virtual bool HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent) override;
	virtual bool HandleKeyUpEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent) override;
	virtual bool HandleAnalogInputEvent(FSlateApplication& SlateApp, const FAnalogInputEvent& InAnalogInputEvent) override;
	virtual bool HandleMouseMoveEvent(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent) override;
	virtual bool HandleMouseButtonDownEvent(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent) override;
	virtual bool HandleMouseButtonUpEvent(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent) override;
	virtual bool HandleMouseButtonDoubleClickEvent(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent) override;
	virtual bool HandleMouseWheelOrGestureEvent(FSlateApplication& SlateApp, const FPointerEvent& InWheelEvent, const FPointerEvent* InGestureEvent) override;
	virtual const TCHAR* GetDebugName() const override { return TEXT("OnScreenInputProcessor"); }
	//~ End IInputProcessor interface

private:
	/** Record a digital press/release and stamp the owning device's activity time. */
	void SetKeyPressed(const FKey& Key, bool bPressed, const FKeyEvent& SourceEvent);

	/** Note that a keyboard/mouse or gamepad event occurred, for last-input-wins. */
	void StampDeviceActivity(const FKey& Key);

	/** Query the platform device registry to refine PadType from a device id. */
	void UpdateDetectedPadType(FInputDeviceId DeviceId);

	/** Append a stick sample to a trail buffer, but only if it moved enough. */
	void RecordStickSample(TArray<struct FStickTrailPoint>& Trail, const FVector2D& Value);

	/**
	 * Flush ALL held input on focus change: held keyboard keys move into the
	 * linger/fade path, other held keys clear, and analog state (sticks,
	 * triggers, touchpad position, trails) resets.  Invoked from Tick on BOTH
	 * focus edges — while the app is inactive and on the first tick after
	 * refocus — because a backgrounded window receives neither the key-up nor
	 * the analog-return-to-center events, so without this a value latched at
	 * focus-loss time would stay on-screen (and the manager's
	 * PruneKeyboardLinger deliberately refuses to evict still-held keys).
	 */
	void FlushHeldInputState();

	/**
	 * State owned by FOnScreenInputsManager.
	 *
	 * Lifetime: the manager keeps the state alive from Show() through Hide().
	 * Before Hide() frees the state it unregisters this processor from
	 * FSlateApplication, so no Handle*Event callback can fire against the
	 * reference after the state is gone.  The reference is bound at
	 * construction and stays valid for the processor's whole lifetime.
	 */
	FOnScreenInputState& State;

	/**
	 * Application-active state as of the previous Tick.
	 * Used to detect activation/deactivation transitions so we can flush held
	 * PressedKeys even in configurations where Slate stops ticking pre-
	 * processors while the app is deactivated — in that case we won't see the
	 * inactive frames, but we WILL see the inactive→active transition on the
	 * first tick after refocus and can flush there.
	 */
	bool bWasApplicationActive = true;
};

#endif // !UE_BUILD_SHIPPING
