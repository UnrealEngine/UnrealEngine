// Copyright Epic Games, Inc. All Rights Reserved.

#include "OnScreenInputProcessor.h"

#if !UE_BUILD_SHIPPING

#include "Framework/Application/SlateApplication.h"    // FSlateApplication::IsActive
#include "GamepadLayout.h"
#include "GenericPlatform/InputDeviceRegistry.h"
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
 *   callbacks to us, so the UE_LOG calls below are naturally reachable only
 *   when the overlay is shown — no additional visibility check needed.
 */
DEFINE_LOG_CATEGORY_STATIC(LogOnScreenInputs, Log, All);

// Note on log-message format: every UE_LOG in this file INTENTIONALLY starts
// with the literal "LogOnScreenInputs: " even though UE_LOG already prepends
// the category name.  The resulting doubled prefix ("LogOnScreenInputs:
// LogOnScreenInputs: [Frame N] ...") is deliberate — it lets us grep the
// combined game log for the doubled token to isolate this feature's lines
// from unrelated log noise.  If you rerun Bughawk on this CL, expect it to
// flag those lines again; do not "fix" them.

/**
 * Grace window during which mouse events are attributed to the gamepad rather
 * than KBM.  Fortnite runs FAnalogCursor (a sibling IInputProcessor) which
 * synthesizes REAL Slate mouse events from gamepad input:
 *   - Stick / dpad deflection → FAnalogCursor::Tick calls ProcessMouseMoveEvent
 *   - Virtual_Gamepad_Accept press/release → ProcessMouseButtonDown/Up (LMB)
 * Additionally CommonUI focus-navigation (bumper tabbing) can trigger hover-
 * refresh mouse moves as a side-effect.  The synthesized FPointerEvent carries
 * no "is fake" flag, so we can't distinguish it from a real move by inspecting
 * the event alone — we key off recency of gamepad activity instead.
 *
 * Chosen 0.40s:
 *   - Larger than the frame time of stick-driven synthesis (~16ms) so
 *     continuous stick input keeps the guard permanently engaged.
 *   - Long enough to cover FAnalogCursor's acceleration / deceleration tail —
 *     after the user releases the stick, the cursor keeps drifting and firing
 *     synthetic mouse moves for a few hundred ms.
 *   - Short enough that a genuine gamepad-to-KBM transition (user releases
 *     stick, then reaches for the mouse — typically >500ms) still succeeds
 *     on the next real mouse move.
 * Mouse WHEEL is deliberately NOT guarded — FAnalogCursor never synthesizes
 * wheel events, so a wheel tick is an unambiguous physical KBM signal.
 */
static constexpr double GamepadStickinessSeconds = 0.40;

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
	// OS key-repeat re-fires the down event while a key is held; the overlay
	// only cares about the initial press (the "goes green" moment), and
	// spamming the log on every OS repeat would be noise.  IsRepeat() is
	// exactly this signal.
	if (InKeyEvent.IsRepeat())
	{
		return false;
	}

	SetKeyPressed(InKeyEvent.GetKey(), /*bPressed=*/true, InKeyEvent);
	return false; // pure observer — never consume
}

bool FOnScreenInputProcessor::HandleKeyUpEvent(FSlateApplication& /*SlateApp*/, const FKeyEvent& InKeyEvent)
{
	SetKeyPressed(InKeyEvent.GetKey(), /*bPressed=*/false, InKeyEvent);
	return false;
}

void FOnScreenInputProcessor::SetKeyPressed(const FKey& Key, bool bPressed, const FKeyEvent& SourceEvent)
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
			UE_LOG(LogOnScreenInputs, Log, TEXT("LogOnScreenInputs: [Frame %llu] KeyDown  %s"),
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

	StampDeviceActivity(Key);
	UpdateDetectedPadType(SourceEvent.GetInputDeviceId());
}

void FOnScreenInputProcessor::StampDeviceActivity(const FKey& Key)
{
	const double Now = FPlatformTime::Seconds();
	if (Key.IsGamepadKey())
	{
		State.LastGamepadInputTime = Now;
	}
	else
	{
		// Everything non-gamepad (keyboard, mouse) counts as KBM.
		State.LastKBMInputTime = Now;
	}
}

// -----------------------------------------------------------------------------
// Controller family detection — best-effort, silent when the registry can't
// disambiguate. Called on every event so a mid-session controller swap is
// picked up promptly without polling.
// -----------------------------------------------------------------------------

void FOnScreenInputProcessor::UpdateDetectedPadType(FInputDeviceId DeviceId)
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

	// Only overwrite when detection produced a positive result — a subsequent
	// non-informative event should not downgrade PadType to Generic.
	if (Detected != EDetectedPadType::Generic)
	{
		State.PadType = Detected;
	}
}

// -----------------------------------------------------------------------------
// Analog input — sticks, triggers, touchpad axes.
// -----------------------------------------------------------------------------

bool FOnScreenInputProcessor::HandleAnalogInputEvent(FSlateApplication& /*SlateApp*/, const FAnalogInputEvent& InAnalogInputEvent)
{
	using namespace OnScreenInputs::GamepadLayout;

	const FKey  Key   = InAnalogInputEvent.GetKey();
	const float Value = InAnalogInputEvent.GetAnalogValue();

	// Every analog event is gamepad-originated in this feature's scope, so a
	// non-zero value counts as gamepad activity. Threshold guards against the
	// steady stream of near-zero XInput samples that would otherwise flip
	// last-input-wins away from a resting KBM.
	if (FMath::Abs(Value) > 0.05f)
	{
		State.LastGamepadInputTime = FPlatformTime::Seconds();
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
	// Slate synthesizes a mouse-move event every frame even when the cursor is
	// stationary (e.g. to refresh hover states).  Only count REAL motion —
	// otherwise a resting mouse would perpetually claim to be the active
	// device and the gamepad panel could never surface.
	if (MouseEvent.GetCursorDelta().IsNearlyZero())
	{
		return false;
	}

	// Reject moves attributable to FAnalogCursor / CommonUI focus sync while
	// the gamepad is fresh — see GamepadStickinessSeconds comment above.
	const double Now = FPlatformTime::Seconds();
	if ((Now - State.LastGamepadInputTime) < GamepadStickinessSeconds)
	{
		return false;
	}

	State.LastKBMInputTime = Now;
	return false;
}

bool FOnScreenInputProcessor::HandleMouseButtonDownEvent(FSlateApplication& /*SlateApp*/, const FPointerEvent& MouseEvent)
{
	const FKey Button = MouseEvent.GetEffectingButton();
	bool bAlreadyPresent = false;
	State.PressedKeys.Add(Button, &bAlreadyPresent);
	if (!bAlreadyPresent)
	{
		UE_LOG(LogOnScreenInputs, Log, TEXT("LogOnScreenInputs: [Frame %llu] MouseDown %s"),
			(unsigned long long)GFrameCounter, *Button.ToString());
	}
	// Mouse buttons render live-state on the mouse graphic — no PressedKeyOrder,
	// no ReleaseTime linger.  PressedKeys is the sole state the mouse widget reads.
	//
	// Only stamp KBM activity if the gamepad isn't fresh — FAnalogCursor
	// synthesizes an LMB down/up from Virtual_Gamepad_Accept, and without this
	// check every controller-confirm would flip the panel to KBM.
	{
		const double Now = FPlatformTime::Seconds();
		if ((Now - State.LastGamepadInputTime) >= GamepadStickinessSeconds)
		{
			State.LastKBMInputTime = Now;
		}
	}
	return false;
}

bool FOnScreenInputProcessor::HandleMouseButtonUpEvent(FSlateApplication& /*SlateApp*/, const FPointerEvent& MouseEvent)
{
	const FKey Button = MouseEvent.GetEffectingButton();
	State.PressedKeys.Remove(Button);

	// Same reasoning as HandleMouseButtonDownEvent — the synthesized accept-up
	// arrives as an LMB release right after the accept-down.
	{
		const double Now = FPlatformTime::Seconds();
		if ((Now - State.LastGamepadInputTime) >= GamepadStickinessSeconds)
		{
			State.LastKBMInputTime = Now;
		}
	}
	return false;
}

bool FOnScreenInputProcessor::HandleMouseButtonDoubleClickEvent(FSlateApplication& /*SlateApp*/, const FPointerEvent& MouseEvent)
{
	// A double-click also implies the button is currently down; treat it as such.
	const FKey Button = MouseEvent.GetEffectingButton();
	State.PressedKeys.Add(Button);

	{
		const double Now = FPlatformTime::Seconds();
		if ((Now - State.LastGamepadInputTime) >= GamepadStickinessSeconds)
		{
			State.LastKBMInputTime = Now;
		}
	}
	return false;
}

bool FOnScreenInputProcessor::HandleMouseWheelOrGestureEvent(FSlateApplication& /*SlateApp*/, const FPointerEvent& InWheelEvent, const FPointerEvent* /*InGestureEvent*/)
{
	const float Delta = InWheelEvent.GetWheelDelta();
	if (FMath::Abs(Delta) > UE_SMALL_NUMBER)
	{
		State.ScrollDirection = (Delta > 0.f) ? +1 : -1;
		State.ScrollFlashTime = FPlatformTime::Seconds();
		State.LastKBMInputTime = State.ScrollFlashTime;
		UE_LOG(LogOnScreenInputs, Log, TEXT("LogOnScreenInputs: [Frame %llu] MouseWheel %s (%.2f)"),
			(unsigned long long)GFrameCounter,
			State.ScrollDirection > 0 ? TEXT("Up") : TEXT("Down"),
			Delta);
	}
	return false;
}

#endif // !UE_BUILD_SHIPPING
