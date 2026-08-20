// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "GenericPlatform/AsyncInputConsumer.h"
#include "Misc/CoreMiscDefines.h"
#include "UObject/ObjectPtr.h"

#include <atomic>

class UEnhancedPlayerInput;
struct FInputKeyEventArgs;

/**
 * FAsyncInputConsumer that consumes queued events from the input thread, and sends them to
 * the correct UEnhancedPlayerInput object for evaluation.
 *
 * This has its input messages drained by the FPhysicsAsyncInputSimCallback, a physics sim callback
 * before each simulation step.
 *
 * There will be two of these (one for the game channel, and one for the platform channel) for each local player.
 */
class FPhysicsAsyncInputConsumer final : public FAsyncInputConsumer
{
public:
	/**
	 * @param InDebugName            Name reported in traces/logs for this instance.
	 * @param bInCoalesceAnalogAxis  Collapse oversampled controller analog axes to the latest
	 *                               sample per drain. True for the Game-channel instance.
	 */
	FPhysicsAsyncInputConsumer(FString&& InDebugName, bool bInCoalesceAnalogAxis);

	/**
	 * Set which player input object this consumer forwards events to.
	 */
	void SetTargetPlayerInput(UEnhancedPlayerInput* InPlayerInput);

	/**
	 * Set which platform user this consumer is for.
	 */
	void SetUserFilter(FPlatformUserId InFilterUser, bool bInAcceptUserlessEvents);

	/**
	 * Drain every queued event into the target player input, in FIFO order (analog axes coalesced
	 * when enabled). Call once per sim step before Enhanced Input evaluation.
	 *
	 * @param InDrainDeltaSeconds  Delta time stamped on forwarded axis events (the sim step dt).
	 */
	void DrainToPlayerInput(float InDrainDeltaSeconds);

	/**
	 * Drop every queued event without dispatching (pause backlogs, retirement). Same serialization
	 * contract as DrainToPlayerInput: the owning subsystem serializes both under its evaluation lock.
	 */
	void DiscardQueuedInput();

	/**
	 * FPlatformTime::Cycles64 producer timestamp of the newest press
	 * 
	 * This is used in a few places to measure latency time
	 * 
	 * 0 until the first press.
	 */
	uint64 GetLastPressEventCycles() const;

protected:
	virtual const TCHAR* GetConsumerName() const override;

	virtual void OnKeyDown(uint64 EventTimestamp, const FInputEventKeyDown& Event) override;
	virtual void OnKeyUp(uint64 EventTimestamp, const FInputEventKeyUp& Event) override;
	virtual void OnMouseDown(uint64 EventTimestamp, const FInputEventMouseDown& Event) override;
	virtual void OnMouseUp(uint64 EventTimestamp, const FInputEventMouseUp& Event) override;
	virtual void OnMouseDoubleClick(uint64 EventTimestamp, const FInputEventMouseDoubleClick& Event) override;
	virtual void OnMouseWheel(uint64 EventTimestamp, const FInputEventMouseWheel& Event) override;
	virtual void OnRawMouseMove(uint64 EventTimestamp, const FInputEventRawMouseMove& Event) override;
	virtual void OnControllerAnalog(uint64 EventTimestamp, const FInputEventControllerAnalog& Event) override;
	virtual void OnControllerButton(uint64 EventTimestamp, const FInputEventControllerButton& Event) override;
	virtual void OnInputFlush(uint64 EventTimestamp, const FInputEventFlush& Event) override;

private:
	/**
	 * Helper to forward input events to the player input object. 
	 */
	void DispatchKeyEvent(const FInputKeyEventArgs& Args, bool bIsPressEdge);

	/**
	 * Returns true if this consumer should forward events for this platform user.
	 */
	bool AcceptsDeviceUser(FPlatformUserId EventUser) const;

	/**
	 * The player input object to forward any input events to
	 */
	TObjectPtr<UEnhancedPlayerInput> TargetPlayerInput = nullptr;

	FPlatformUserId FilterUser = PLATFORMUSERID_NONE;
	bool bAcceptUserlessEvents = true;

	FString DebugName;

	/** Device id stamped on keyboard/mouse events, whose payloads carry none. Cached on construction. */
	FInputDeviceId DefaultKeyboardMouseDevice;

	/** Sim step dt of the drain in flight, stamped on forwarded axis events. */
	float DrainDeltaSeconds = 1.0f / 60.0f;

	std::atomic<uint64> LastPressEventCycles { 0 };
};
