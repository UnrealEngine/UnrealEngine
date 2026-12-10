// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Delegates/Delegate.h"
#include "Input/Events.h"
#include "Math/Vector2D.h"

namespace UE::Audio::WidgetToolkit
{
	// Delegates the interactive elements (slider bar, knob dial) report raw input through; the owning
	// compound widget quantizes through its mapper and pushes the snapped value back.

	// Mouse captured for a drag (left press on the interactive area).
	DECLARE_DELEGATE(FOnAudioToolkitValueControlDragStarted);

	// Raw normalized position from a click or drag.
	DECLARE_DELEGATE_OneParam(FOnAudioToolkitValueControlDragged, float /*InRawNormalizedValue*/);

	// Mouse released after a captured drag.
	DECLARE_DELEGATE(FOnAudioToolkitValueControlDragFinished);

	// Wheel notches; positive is wheel-up. The multiplier is the editor-standard modifier scale (Shift 10x, Ctrl 0.1x).
	// Returns whether the wheel was consumed; false lets the event pass on (e.g. to a parent scroll box).
	DECLARE_DELEGATE_RetVal_TwoParams(bool, FOnAudioToolkitValueControlWheel, float /*InWheelDelta*/, float /*InStepMultiplier*/);

	// A Ctrl+click released before the cursor moved past the drag threshold.
	DECLARE_DELEGATE(FOnAudioToolkitValueControlResetRequested);

	namespace ValueControlInput
	{
		// Editor-standard input multipliers, matching SSpinBox's defaults: Ctrl is fine (0.1x), Shift is coarse (10x).
		constexpr float CtrlMultiplier       = 0.1f;
		constexpr float ShiftWheelMultiplier = 10.0f;

		// Drags use a gentler coarse factor: 10x sweeps the bounded travel far too fast under the cursor.
		constexpr float ShiftDragMultiplier = 2.0f;

		// The active modifier multiplier for an input event; 1 with no modifier held.
		inline float GetInputEventMultiplier(const FInputEvent& InEvent, float InShiftMultiplier)
		{
			if (InEvent.IsShiftDown())
			{
				return InShiftMultiplier;
			}
			else if (InEvent.IsControlDown())
			{
				return CtrlMultiplier;
			}

			return 1.0f;
		}
	}

	// Anchored relative-drag state: the value adjusts from the anchor by the cursor's travel-axis delta,
	// scaled by the modifier multiplier. Re-anchor whenever the multiplier changes mid-drag so switching
	// modes never jumps the value. The slider engages this only for modifier drags (a plain drag is
	// absolute jump-to-cursor); a knob drag is always anchored.
	struct FAudioToolkitValueControlDragState
	{
		void Anchor(float InMultiplier, float InNormalizedValue, const FVector2f& InLocalPosition)
		{
			Multiplier     = InMultiplier;
			AnchorValue    = InNormalizedValue;
			AnchorPosition = InLocalPosition;
		}

		// The dragged value for a cursor delta from the anchor (positive toward travel end), over the
		// travel length that maps the delta to normalized units.
		float ComputeDraggedValue(float InCursorDelta, float InTravel) const
		{
			return FMath::Clamp(AnchorValue + Multiplier * InCursorDelta / InTravel, 0.0f, 1.0f);
		}

		float Multiplier  = 1.0f;
		float AnchorValue = 0.0f;
		FVector2f AnchorPosition = FVector2f::ZeroVector;
	};

	// A Ctrl press stays a pending reset click until the cursor travels past the drag threshold, after which it is an
	// ordinary fine drag. Only a mouse up while still pending resets; a stolen capture never does.
	struct FAudioToolkitValueControlResetClickState
	{
		// A Ctrl press starts a pending click at the press position (screen space, the space the drag threshold is measured
		// in); any other press clears a previous one.
		void HandlePress(const FPointerEvent& InPressEvent)
		{
			if (InPressEvent.IsControlDown())
			{
				PressPosition = InPressEvent.GetScreenSpacePosition();
				bPending      = true;
				bReleased     = false;
			}
			else
			{
				Reset();
			}
		}

		void Reset()
		{
			bPending  = false;
			bReleased = false;
		}

		// Ends the pending click once the cursor is farther than InTriggerDistance from the press; returns true on the
		// move that ends it, so the caller can re-anchor its drag there.
		bool EndIfTravelled(const FVector2f& InScreenPosition, float InTriggerDistance)
		{
			if (bPending && FVector2f::DistSquared(InScreenPosition, PressPosition) > FMath::Square(InTriggerDistance))
			{
				bPending = false;

				return true;
			}

			return false;
		}

		// Records a mouse up; the capture loss it causes completes the reset when the click is still pending.
		void MarkReleased()
		{
			bReleased = bPending;
		}

		// True when the capture loss completes a reset click. Clears the state either way.
		bool ConsumeReset()
		{
			const bool bReset = bPending && bReleased;

			Reset();

			return bReset;
		}

		bool IsPending() const
		{
			return bPending;
		}

		FVector2f PressPosition = FVector2f::ZeroVector;
		bool bPending  = false;
		bool bReleased = false;
	};
}
