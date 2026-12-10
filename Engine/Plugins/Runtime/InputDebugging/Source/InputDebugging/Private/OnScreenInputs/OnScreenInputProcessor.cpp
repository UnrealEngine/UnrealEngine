// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "OnScreenInputProcessor.h"

#if !UE_BUILD_SHIPPING

#include "Framework/Application/SlateApplication.h"    // FSlateApplication::IsActive
#include "GamepadLayout.h"
#include "HAL/PlatformTime.h"
#include "InputCoreTypes.h"
#include "Input/Events.h"
#include "Logging/LogMacros.h"
#include "Misc/CoreMiscDefines.h"
#include "OnScreenInputState.h"

/**
 * Log category for OnScreenInputs.  Default verbosity is Log so entries print
 * unconditionally in Development builds; per the design each line is emitted
 * once per digital press that lights up the overlay green (no repeats, no
 * analog spam).  GFrameCounter is included in every message so the log lines
 * correlate 1:1 with the overlay's frame counter text.
 *
 * "Only while the overlay is open" gate:
 *   FOnScreenInputsManager::Show() registers this processor with FSlateApplication;
 *   Hide() unregisters it.  While unregistered, Slate never dispatches Handle*
 *   callbacks to us, so the UE_LOGF calls below are naturally reachable only
 *   when the overlay is shown — no additional visibility check needed.
 */
DEFINE_LOG_CATEGORY_STATIC(LogOnScreenInputs, Log, All);

// Note on log-message format: every UE_LOGF in this file INTENTIONALLY starts
// with the literal "LogOnScreenInputs: " even though UE_LOGF already prepends
// the category name.  The resulting doubled prefix ("LogOnScreenInputs:
// LogOnScreenInputs: [Frame N] ...") is deliberate — it lets us grep the
// combined game log for the doubled token to isolate this feature's lines
// from unrelated log noise.  If you rerun Bughawk on this CL, expect it to
// flag those lines again; do not "fix" them.


/**
 * "Keyboard key" predicate.
 *
 * FKey doesn't expose IsKeyboardKey() in this branch (only IsGamepadKey /
 * IsMouseButton / IsTouch / IsGesture / IsAnalog), so we derive it: a keyboard
 * key is anything digital that isn't one of the non-keyboard classifications.
 * Only keyboard keys participate in the ordered-render / release-linger flow.
 */
static bool IsKeyboardKey(const FKey& Key)
{
	return !Key.IsGamepadKey()
		&& !Key.IsMouseButton()
		&& !Key.IsTouch()
		&& !Key.IsGesture()
		&& !Key.IsAnalog();
}


FOnScreenInputProcessor::FOnScreenInputProcessor(FOnScreenInputState& InState)
	: State(InState)
{
}

void FOnScreenInputProcessor::Tick(const float /*DeltaTime*/, FSlateApplication& SlateApp, TSharedRef<ICursor> /*Cursor*/)
{
	// Trail decay and keyboard-linger eviction are driven by the manager's Tick.
	//
	// The one thing we must handle here is focus loss: when the application is
	// deactivated (alt-tab / focus stolen) while a key is held, the OS stops
	// delivering the matching key-up to our window, so the key would remain in
	// PressedKeys forever — a permanently-green keycap that PruneKeyboardLinger
	// deliberately refuses to evict (it skips still-held keys).
	//
	// Flush on BOTH edges so we're robust regardless of whether Slate ticks us
	// while the app is deactivated:
	//   * If we are ticked while inactive → flush immediately (bIsActive == false).
	//   * If we are NOT ticked while inactive → the very first tick after
	//     refocus sees bIsActive == true && bWasApplicationActive == false and
	//     flushes then.
	const bool bIsActive = SlateApp.IsActive();
	const bool bJustReactivated = bIsActive && !bWasApplicationActive;

	if (!bIsActive || bJustReactivated)
	{
		FlushHeldInputState();
	}

	bWasApplicationActive = bIsActive;
}

void FOnScreenInputProcessor::FlushHeldInputState()
{
	const double Now = FPlatformTime::Seconds();

	// Digital: begin the linger fade for held keyboard keys so they animate
	// out rather than vanishing; non-keyboard keys just clear.
	for (const FKey& Key : State.PressedKeys)
	{
		if (IsKeyboardKey(Key))
		{
			State.ReleaseTime.FindOrAdd(Key) = Now;
		}
	}
	State.PressedKeys.Reset();

	// Analog: sticks / triggers / touchpad have no "release" event either, so
	// a value latched by the last analog event before focus loss would stay
	// on-screen indefinitely (e.g. a half-filled trigger, a deflected stick
	// dot).  Reset them and drop the trails so the panel returns to rest.
	State.LeftStick    = FVector2D::ZeroVector;
	State.RightStick   = FVector2D::ZeroVector;
	State.LeftTrigger  = 0.f;
	State.RightTrigger = 0.f;
	State.TouchpadPos  = FVector2D::ZeroVector;
	State.LeftStickTrail.Reset();
	State.RightStickTrail.Reset();
}

// -----------------------------------------------------------------------------
// Digital keys / buttons
// -----------------------------------------------------------------------------

bool FOnScreenInputProcessor::HandleKeyDownEvent(FSlateApplication& /*SlateApp*/, const FKeyEvent& InKeyEvent)
{
	// Record repeats so focus-loss recovery can restore held state, while
	// SetKeyPressed suppresses duplicate logging for an already-held key.
	SetKeyPressed(InKeyEvent.GetKey(), /*bPressed=*/true, InKeyEvent);
	return false; // pure observer — never consume
}

bool FOnScreenInputProcessor::HandleKeyUpEvent(FSlateApplication& /*SlateApp*/, const FKeyEvent& InKeyEvent)
{
	SetKeyPressed(InKeyEvent.GetKey(), /*bPressed=*/false, InKeyEvent);
	return false;
}

void FOnScreenInputProcessor::SetKeyPressed(const FKey& Key, const bool bPressed, const FKeyEvent& SourceEvent)
{
	const bool bIsKeyboardKey = IsKeyboardKey(Key);

	if (bPressed)
	{
		// Re-press during the linger window clears the release timestamp so the
		// keycap flips straight back to filled/held.
		State.ReleaseTime.Remove(Key);

		bool bAlreadyHeld = false;
		State.PressedKeys.Add(Key, &bAlreadyHeld);

		// Only keyboard keys participate in the ordered-render / linger flow.
		// Gamepad buttons render live-state on the gamepad graphic; mouse
		// buttons the same on the mouse graphic — neither needs strip order.
		//
		// Use AddUnique so we can't produce duplicate entries no matter how the
		// state got here — critical because PressedKeyOrder and PressedKeys are
		// intentionally decoupled during linger, so a re-press whose key is
		// still lingering in the order array would otherwise double-add.
		if (bIsKeyboardKey)
		{
			State.PressedKeyOrder.AddUnique(Key);
		}

		if (!bAlreadyHeld)
		{
			UE_LOGF(LogOnScreenInputs, Log, "LogOnScreenInputs: [Frame %llu] KeyDown  %ls",
				(unsigned long long)GFrameCounter, *Key.ToString());
		}
	}
	else
	{
		if (State.PressedKeys.Remove(Key) > 0)
		{
			if (bIsKeyboardKey)
			{
				// Keyboard: keep the entry in PressedKeyOrder — the widget will
				// keep drawing it (as a fading outline) until the manager evicts
				// it after the configured linger duration.
				State.ReleaseTime.Add(Key, FPlatformTime::Seconds());
			}
			else
			{
				// Non-keyboard (gamepad button reaching this path via key-up):
				// no linger, no PressedKeyOrder participation, just leave.
			}
		}
	}

	// Controller-family detection only makes sense for gamepad events. Keyboard
	// and mouse device ids must not reset a previously detected pad family.
	if (Key.IsGamepadKey())
	{
		UpdateDetectedPadType(SourceEvent.GetInputDeviceId());
	}
}


// -----------------------------------------------------------------------------
// Controller family detection — best-effort and silent when the registry can't
// disambiguate. Called only for gamepad-classified events. A recognized hardware
// identifier sets the matching family; a non-empty unrecognized identifier resets
// PadType to Generic. Invalid ids or missing registry descriptors leave PadType
// unchanged — detection is best-effort, not authoritative.
// -----------------------------------------------------------------------------

void FOnScreenInputProcessor::UpdateDetectedPadType(const FInputDeviceId DeviceId)
{
	if (!DeviceId.IsValid())
	{
		return;
	}

	const TOptional<FInputDeviceDescriptor> Desc = FInputDeviceRegistry::FindDescriptor(DeviceId);
	if (!Desc.IsSet())
	{
		return;
	}

	// HardwareDeviceIdentifier is a platform-specific FName like "PS5_Controller",
	// "XSX_Controller", "Windows_Controller", etc. We pattern-match generously —
	// unknown strings fall through to Generic (which just means "no glyph swap").
	const FString Id = Desc->HardwareDeviceIdentifier.ToString();
	if (Id.IsEmpty())
	{
		return;
	}

	EDetectedPadType Detected = EDetectedPadType::Generic;
	if      (Id.Contains(TEXT("PS4"))     || Id.Contains(TEXT("PS5"))       || Id.Contains(TEXT("Sony")))       { Detected = EDetectedPadType::PlayStation; }
	else if (Id.Contains(TEXT("Xbox"))    || Id.Contains(TEXT("XSX"))       || Id.Contains(TEXT("XBoxOne")))    { Detected = EDetectedPadType::Xbox; }
	else if (Id.Contains(TEXT("Switch"))  || Id.Contains(TEXT("Nintendo"))  || Id.Contains(TEXT("NX")))         { Detected = EDetectedPadType::Nintendo; }

	State.PadType = Detected;
}

// -----------------------------------------------------------------------------
// Analog input — sticks, triggers, touchpad axes.
// -----------------------------------------------------------------------------

bool FOnScreenInputProcessor::HandleAnalogInputEvent(FSlateApplication& /*SlateApp*/, const FAnalogInputEvent& InAnalogInputEvent)
{
	using namespace OnScreenInputs::GamepadLayout;

	const FKey  Key   = InAnalogInputEvent.GetKey();
	const float Value = InAnalogInputEvent.GetAnalogValue();

	// Controller-family detection requires a gamepad-classified analog key with a
	// meaningful deflection; near-zero samples and non-gamepad analog sources are
	// ignored so they cannot reset a previously detected pad family.
	if (Key.IsGamepadKey() && FMath::Abs(Value) > 0.05f)
	{
		UpdateDetectedPadType(InAnalogInputEvent.GetInputDeviceId());
	}

	if (Key == EKeys::Gamepad_LeftX)
	{
		State.LeftStick.X = Value;
		RecordStickSample(State.LeftStickTrail, State.LeftStick);
	}
	else if (Key == EKeys::Gamepad_LeftY)
	{
		State.LeftStick.Y = Value;
		RecordStickSample(State.LeftStickTrail, State.LeftStick);
	}
	else if (Key == EKeys::Gamepad_RightX)
	{
		State.RightStick.X = Value;
		RecordStickSample(State.RightStickTrail, State.RightStick);
	}
	else if (Key == EKeys::Gamepad_RightY)
	{
		State.RightStick.Y = Value;
		RecordStickSample(State.RightStickTrail, State.RightStick);
	}
	else if (Key == EKeys::Gamepad_LeftTriggerAxis)
	{
		State.LeftTrigger = FMath::Clamp(Value, 0.f, 1.f);
	}
	else if (Key == EKeys::Gamepad_RightTriggerAxis)
	{
		State.RightTrigger = FMath::Clamp(Value, 0.f, 1.f);
	}
	else if (Key == EKeys::Gamepad_Special_Left_X)
	{
		State.TouchpadPos.X = Value;
	}
	else if (Key == EKeys::Gamepad_Special_Left_Y)
	{
		State.TouchpadPos.Y = Value;
	}

	return false;
}

void FOnScreenInputProcessor::RecordStickSample(TArray<FStickTrailPoint>& Trail, const FVector2D& Value)
{
	using namespace OnScreenInputs::GamepadLayout;

	// Skip samples that haven't moved meaningfully from the last recorded point.
	// This is the "don't add if not moving" optimization: a resting stick emits
	// no trail data, and the trail always represents actual motion.
	if (Trail.Num() > 0)
	{
		const FVector2D& LastValue = Trail.Last().Value;
		if (FVector2D::DistSquared(LastValue, Value) < FMath::Square(StickTrailMoveThreshold))
		{
			return;
		}
	}

	Trail.Add({ FPlatformTime::Seconds(), Value });
}

// -----------------------------------------------------------------------------
// Mouse — buttons handled as generic keys, wheel handled explicitly.
// -----------------------------------------------------------------------------

bool FOnScreenInputProcessor::HandleMouseMoveEvent(FSlateApplication& /*SlateApp*/, const FPointerEvent& MouseEvent)
{
	// Mouse motion is deliberately ignored; mouse buttons and wheel events drive
	// the mouse visualization, while CommonInput owns input-method arbitration.
	return false;
}

bool FOnScreenInputProcessor::HandleMouseButtonDownEvent(FSlateApplication& /*SlateApp*/, const FPointerEvent& MouseEvent)
{
	const FKey Button = MouseEvent.GetEffectingButton();
	bool bAlreadyPresent = false;
	State.PressedKeys.Add(Button, &bAlreadyPresent);
	if (!bAlreadyPresent)
	{
		UE_LOGF(LogOnScreenInputs, Log, "LogOnScreenInputs: [Frame %llu] MouseDown %ls",
			(unsigned long long)GFrameCounter, *Button.ToString());
	}
	// Mouse buttons render live-state on the mouse graphic — no PressedKeyOrder,
	// no ReleaseTime linger.  PressedKeys is the sole state the mouse widget reads.
	//
	return false;
}

bool FOnScreenInputProcessor::HandleMouseButtonUpEvent(FSlateApplication& /*SlateApp*/, const FPointerEvent& MouseEvent)
{
	const FKey Button = MouseEvent.GetEffectingButton();
	State.PressedKeys.Remove(Button);

	return false;
}

bool FOnScreenInputProcessor::HandleMouseButtonDoubleClickEvent(FSlateApplication& /*SlateApp*/, const FPointerEvent& MouseEvent)
{
	// A double-click also implies the button is currently down; treat it as such.
	const FKey Button = MouseEvent.GetEffectingButton();
	State.PressedKeys.Add(Button);

	return false;
}

bool FOnScreenInputProcessor::HandleMouseWheelOrGestureEvent(FSlateApplication& /*SlateApp*/, const FPointerEvent& InWheelEvent, const FPointerEvent* /*InGestureEvent*/)
{
	const float Delta = InWheelEvent.GetWheelDelta();
	if (FMath::Abs(Delta) > UE_SMALL_NUMBER)
	{

		State.ScrollDirection = (Delta > 0.f) ? +1 : -1;
		State.ScrollFlashTime = FPlatformTime::Seconds();
		UE_LOGF(LogOnScreenInputs, Log, "LogOnScreenInputs: [Frame %llu] MouseWheel %ls (%.2f)",
			(unsigned long long)GFrameCounter,
			State.ScrollDirection > 0 ? TEXT("Up") : TEXT("Down"),
			Delta);
	}
	return false;
}

#endif // !UE_BUILD_SHIPPING
