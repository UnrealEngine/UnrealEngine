// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#if !UE_BUILD_SHIPPING

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "InputCoreTypes.h"
#include "Math/Vector2D.h"

/** Best-effort detection of the connected controller family. */
enum class EDetectedPadType : uint8
{
	/** Detection failed or the platform can't disambiguate (e.g. generic XInput on PC). */
	Generic,
	PlayStation,
	Xbox,
	Nintendo,
};

/** One sample of an analog stick position, timestamped for trail-age pruning. */
struct FStickTrailPoint
{
	double        TimeSeconds = 0.0;
	FVector2D     Value = FVector2D::ZeroVector; // normalized (-1..+1) per axis
};

/**
 * Runtime state shared between the input processor (writer) and the overlay
 * widgets (readers).
 *
 * Threading: both Slate input dispatch and Slate paint run on the game thread,
 * so this struct is single-threaded by construction — no locks required.  The
 * processor writes during HandleXxxEvent callbacks and the widgets read during
 * OnPaint / Tick, all on the same thread.
 *
 * Lifetime: owned by FOnScreenInputsManager for as long as the overlay is
 * enabled.  Recreated fresh each time `showdebug OnScreenInputs` toggles on so
 * we never accidentally read stale data from a previous session.  See
 * FOnScreenInputsManager::Hide() for the teardown ordering contract.
 */
struct FOnScreenInputState
{
	// ------------------------------------------------------------------
	// Digital state.
	//
	// PressedKeys is the O(1) "is this key CURRENTLY held?" query — added on
	// key-down and removed on key-up regardless of device. It is also cleared
	// wholesale by the processor's FlushHeldInputState() while inactive and on
	// the first tick after refocus (the OS won't deliver key-ups to a background
	// window).  Every widget uses this
	// for live "fill green" state.
	//
	// PressedKeyOrder feeds the KEYBOARD render strip.  APPENDS come only from
	// the processor's SetKeyPressed(), gated on IsKeyboardKey() (derived as
	// "not gamepad, not mouse, not touch, not gesture, not analog" — see
	// OnScreenInputProcessor.cpp).  That gate is the SOLE render filter:
	// SKeyboardInputWidget draws every entry it finds here without a further
	// classification check, so loosening the processor-side gate would show
	// the extra keys as keycaps.  REMOVALS come from the manager's
	// PruneKeyboardLinger() once a released key's linger has elapsed.
	//
	// The array intentionally diverges from PressedKeys during the release-
	// linger window: it contains every key that should still be RENDERED,
	// held or fading.  Held keys are also in PressedKeys; fading keys are in
	// ReleaseTime.  Only the manager evicts entries once their linger has
	// expired.
	// ------------------------------------------------------------------
	TSet<FKey>    PressedKeys;
	TArray<FKey>  PressedKeyOrder;

	// ------------------------------------------------------------------
	// Per-key release timestamps.  Same "keyboard only, best-effort via the
	// IsKeyboardKey() heuristic" caveat applies as PressedKeyOrder above.
	// A key is ABSENT here while currently held (any prior stamp is cleared
	// on re-press) and PRESENT while its keycap is fading out.
	// ------------------------------------------------------------------
	TMap<FKey, double> ReleaseTime;

	// ------------------------------------------------------------------
	// Analog gamepad state.
	// ------------------------------------------------------------------
	FVector2D LeftStick  = FVector2D::ZeroVector;   // (-1..+1, -1..+1)
	FVector2D RightStick = FVector2D::ZeroVector;
	float     LeftTrigger  = 0.f;                    // 0..1
	float     RightTrigger = 0.f;

	// ------------------------------------------------------------------
	// PS touchpad — analog X/Y position on the touchpad when the underlying
	// platform reports it (native PlayStation / WinDualShock plugin).  Live
	// "touched" state is read from PressedKeys via Gamepad_Special_Left_Touched.
	// There is intentionally no bool mirror stored here.
	//
	// Note on Gamepad_Special_Left: the engine keymap uses that same FKey for
	// what appears on-screen as two different elements — the PS touchpad's
	// clickable surface AND the "View/Share" small special button (see
	// SGamepadInputWidget::DrawTouchpad and DrawSpecialButtons; and
	// GamepadLayout.h SpecialLeftCenter is described as "View / Share").
	// This is intentional — both consumers read the same key, so pressing
	// the touchpad on a PS controller lights both up on the overlay.  Do not
	// try to disambiguate them at the state level; the visual double-lit is
	// accurate to how the platform reports the input.
	// ------------------------------------------------------------------
	FVector2D TouchpadPos = FVector2D::ZeroVector;   // (-1..+1, -1..+1)

	// ------------------------------------------------------------------
	// Thumbstick trails — appended only when the value actually moves (see
	// OnScreenInputs::GamepadLayout::StickTrailMoveThreshold in
	// GamepadLayout.h).  Pruned by the manager each tick so paint doesn't
	// have to.
	// ------------------------------------------------------------------
	TArray<FStickTrailPoint> LeftStickTrail;
	TArray<FStickTrailPoint> RightStickTrail;

	// ------------------------------------------------------------------
	// Mouse scroll — brief directional flash. ScrollFlashTime is when the
	// most recent wheel event landed; widgets fade based on age. Direction remains
	// at its last value until the next wheel event or state recreation.
	// ------------------------------------------------------------------
	double ScrollFlashTime = 0.0;
	int32  ScrollDirection = 0;   // -1 = down, 0 = none, +1 = up

	/** True when CommonInput reports the gamepad input method as active. */
	bool bIsGamepadInputActive = false;

	/** Best-effort family; drives touchpad visibility and future glyph labels. */
	EDetectedPadType PadType = EDetectedPadType::Generic;
};

#endif // !UE_BUILD_SHIPPING
