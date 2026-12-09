// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/Ticker.h"
#include "CoreTypes.h"
#include "GenericPlatform/GenericApplication.h"
#include "Input/WEInputCapture.h"
#include "Input/WEKeyboard.h"
#include "InputCoreTypes.h"
#include "Math/Vector2D.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

namespace UE::WidgetExecutor::Private
{
	/** A finger TouchStart put down and nothing has lifted yet. */
	struct FHeldTouch
	{
		FInputDeviceId DeviceId;
		int32 SlateUserIndex = INDEX_NONE;
		FVector2D Position = FVector2D::ZeroVector;

		/** Tells this hold from a later one on the same touch index, for a Touch call that must only lift its own fingers. */
		uint32 HoldId = 0;
	};

	/** An axis AnalogInput left at a value until something returns it to 0. */
	struct FHeldAxis
	{
		FResolvedKey Axis;
		float Value = 0.0f;
	};

	/** Routes one analog axis value to the key's Slate user. Returns whether a widget handled it. */
	bool SendAnalog(const FResolvedKey& Axis, float Value);

	/** An axis AnalogInput holds at a value for a duration, resent every frame until it ends or is released. */
	struct FTimedAxisHold;

	/**
	 * The button or finger a Click or Drag call keeps down across frames. Tracked so ReleaseHeldInput, the end of a
	 * game world and the teardown of the subsystem let go of it early. The call's own step then finds it released
	 * and resolves.
	 */
	struct FCallPointerHold
	{
		/** Lets go of the button or finger where the pointer is. */
		TUniqueFunction<void()> Release;
		bool bReleased = false;
	};

	/**
	 * Input the split tools (MouseDown, TouchStart, KeyDown, a held AnalogInput) left held between tool calls. Tracked
	 * apart from Slate's own pressed state, so releasing never lifts a button the user is physically holding.
	 *
	 * A watchdog releases everything once WidgetExecutor.HeldInputTimeoutSeconds pass without a held-input tool call,
	 * so an agent that loses track of a hold cannot leave capture stuck on a widget. Destroying the tracker, when the
	 * subsystem is torn down, releases everything too.
	 */
	class FHeldInput
	{
	public:
		~FHeldInput();

		/** Restarts the watchdog's inactivity clock, starting the watchdog when anything is held. */
		void NoteActivity();

		/** Releases every button, finger, key and axis still held. Returns how many. */
		int32 ReleaseAll();

		/** Mouse buttons MouseDown pressed and nothing released yet. */
		TSet<FKey> MouseButtons;

		/** Fingers by touch index. */
		TMap<int32, FHeldTouch> Touches;

		/**
		 * Counts a Touch call as running until EndTouchCall. Its fingers are held like any other, so the watchdog would
		 * otherwise release them mid-gesture: it waits for the call to end, as for a Click or a Drag.
		 *
		 * CursorBefore is where the cursor was before the call moved it. The first of the calls running keeps it, and
		 * the last one to end puts the cursor back there, so calls that overlap leave it where it was before any of
		 * them, not at a finger of one still running when another started.
		 */
		void BeginTouchCall(const FVector2D& CursorBefore);
		void EndTouchCall();

		/** A new FHeldTouch::HoldId. */
		uint32 MakeTouchHoldId()
		{
			return NextTouchHoldId++;
		}

		/**
		 * Keys KeyDown or a running PressKey pressed, each with the user it went to, in press order. The modifier keys
		 * among them are down for every later key event of that user, as a keyboard reports them. Read only: HoldKey
		 * and ForgetKey change it.
		 */
		TArray<FResolvedKey> Keys;

		/** Axes AnalogInput left at a non-zero value. */
		TArray<FHeldAxis> Axes;

		/** Timed AnalogInput holds still running. Each ends by itself, so the watchdog does not count them. */
		TArray<TWeakPtr<FTimedAxisHold>> TimedAxes;

		/**
		 * Starts tracking what a Click or Drag call holds down. It ends by itself too, so the watchdog does not count
		 * it, and waits for it to end before releasing what else is held.
		 */
		void TrackCallPointerHold(const TSharedRef<FCallPointerHold>& Hold);

		/**
		 * Starts holding Key for its user, or finds the hold already there. Returns the id of that hold, which is a
		 * new one each time the key is held again after a release.
		 */
		uint32 HoldKey(const FResolvedKey& Key);

		/** True while the hold HoldId names is still there, ie: nothing has released the key since HoldKey returned it. */
		bool IsKeyHeldBy(const FResolvedKey& Key, uint32 HoldId) const;

		/** Index of the entry in Items for the same key and Slate user as Key, or INDEX_NONE. */
		static int32 FindKey(const TArray<FResolvedKey>& Items, const FResolvedKey& Key);

		/** Key with the modifier keys KeyDown holds for its user added to its own, as its events should carry them. */
		FResolvedKey WithHeldModifiers(const FResolvedKey& Key) const;

		/** Own with the modifier keys KeyDown holds for the Slate user added. */
		FModifierKeysState WithHeldModifiers(const FModifierKeysState& Own, int32 SlateUserIndex) const;

		/** Ends the hold KeyDown has on Key for its user, as releasing a held key on a keyboard does. True when there was one. */
		bool ForgetKey(const FResolvedKey& Key);

		/** True when a button, finger, key or axis is held, timed axis holds aside. */
		bool IsHoldingAnything() const;

		/** Seconds before the watchdog releases everything, or 0 when nothing is held or the watchdog is off. */
		double GetSecondsUntilAutoRelease() const;

	private:

		bool TickWatchdog(float DeltaTime);

		/** True while a Click, a Drag, a Touch or a timed AnalogInput is still running. */
		bool IsCallRunning() const;

		/** The hold id of each entry of Keys, by index. */
		TArray<uint32> KeyHoldIds;
		uint32 NextKeyHoldId = 1;
		uint32 NextTouchHoldId = 1;
		int32 RunningTouchCalls = 0;

		/** Where the cursor was before the first of the Touch calls running. */
		FVector2D CursorBeforeTouchCalls = FVector2D::ZeroVector;

		TArray<TWeakPtr<FCallPointerHold>> CallPointerHolds;

		double LastActivityTime = 0.0;

		/** Alive while a button or finger is held, so the pressed widget stays hovered between tool calls with the application in the background. */
		TUniquePtr<FScopedInactiveAppInput> InactiveAppInput;

		FTSTicker::FDelegateHandle WatchdogHandle;
	};

	/**
	 * Modifiers with the modifier keys KeyDown holds for the keyboard's user added, as a mouse reports them while
	 * the person at the keyboard holds Shift. Modifiers unchanged when HeldInput is null.
	 */
	FModifierKeysState WithHeldKeyboardModifiers(const TSharedPtr<FHeldInput>& HeldInput, const FModifierKeysState& Modifiers);
}
