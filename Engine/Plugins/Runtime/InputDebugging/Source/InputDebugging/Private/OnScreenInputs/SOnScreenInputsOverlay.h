// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#if !UE_BUILD_SHIPPING

#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

struct FOnScreenInputState;
class  SGamepadInputWidget;
class  SKeyboardInputWidget;
class  SMouseInputWidget;

/**
 * Root debug-overlay widget.
 *
 * Owns the fixed logical size, the optional translucent background panel, and
 * the device-switching visibility logic.  Composes three child widgets:
 * SGamepadInputWidget, SKeyboardInputWidget and SMouseInputWidget. The
 * visible child is selected from bIsGamepadInputActive, mirrored from
 * CommonInput's authoritative input-method state.
 *
 * An active timer runs while the widget is present so paints keep occurring
 * every frame; without it the fading stick trail and the analog trigger fill
 * would only update on discrete input events and appear frozen between them.
 */
class SOnScreenInputsOverlay : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SOnScreenInputsOverlay)
		: _State(nullptr)
	{}
		/** Non-owning pointer to state owned by FOnScreenInputsManager. */
		SLATE_ARGUMENT(const FOnScreenInputState*, State)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/**
	 * Null this widget's state pointer and cascade to child widgets so they
	 * early-out of OnPaint rather than dereferencing state the manager is
	 * about to free.  See FOnScreenInputsManager::Hide() for the teardown
	 * contract.  Safe to call multiple times.
	 */
	void DetachState();

private:
	/**
	 * Returns HitTestInvisible when the gamepad panel should draw, Collapsed
	 * otherwise.  HitTestInvisible (rather than Visible) keeps the overlay
	 * from stealing hit-testing from the game beneath it — this is a debug
	 * observer, not an interactive widget.
	 */
	EVisibility GetGamepadVisibility() const;

	/** Same visibility semantics as GetGamepadVisibility, for the KBM panel. */
	EVisibility GetKBMVisibility() const;

	/** Active-timer callback used purely to force a repaint each frame. */
	EActiveTimerReturnType HandleRepaintTick(double InCurrentTime, float InDeltaTime);

	/** TAttribute source for the frame counter text at the top of the panel. */
	FText GetFrameCounterText() const;

	/**
	 * Shared state, read-only.  Valid from Construct() until DetachState() is
	 * called by the manager during teardown; visibility accessors null-check it
	 * so paints after detach are safe.
	 */
	const FOnScreenInputState* State = nullptr;

	TSharedPtr<SGamepadInputWidget>  GamepadWidget;
	TSharedPtr<SKeyboardInputWidget> KeyboardWidget;
	TSharedPtr<SMouseInputWidget>    MouseWidget;
};

#endif // !UE_BUILD_SHIPPING
