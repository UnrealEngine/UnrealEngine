// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Framework/Application/SoftwareFallbackGestureRecognizer.h"

#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"
#include "HAL/PlatformTime.h"
#include "Math/Rotator.h"
#include "Math/UnrealMathUtility.h"

float  FSoftwareFallbackGestureRecognizer::TapMaxTravel = 10.0f;
double FSoftwareFallbackGestureRecognizer::TapMaxSeconds = 0.3;
double FSoftwareFallbackGestureRecognizer::LongPressSeconds = 0.5;
float  FSoftwareFallbackGestureRecognizer::FlickMinTravelSquared = 10000.0f;
double FSoftwareFallbackGestureRecognizer::FlickMaxSeconds = 0.25;
float  FSoftwareFallbackGestureRecognizer::FlickMinSpeed = 500.0f;
float  FSoftwareFallbackGestureRecognizer::RotationSlopDegrees = 10.0f;

namespace
{
	// Below a pixel the span is degenerate rather than pinched, and its log would swamp a real sample.
	constexpr double MinPinchSpanPixels = 1.0;

	// Angle (degrees, [0,360)) of the vector from B to A. Matches FGestureRecognizer's convention.
	double AngleBetweenDegrees(const FVector2D& A, const FVector2D& B)
	{
		return FRotator::ClampAxis(static_cast<float>(FMath::RadiansToDegrees(FMath::Atan2(A.Y - B.Y, A.X - B.X))));
	}

	// Wrap into (-180, 180] so incremental rotation accumulates across the 0/360 seam.
	double WrapAngleDegrees(double Degrees)
	{
		Degrees = FMath::Fmod(Degrees, 360.0);
		if (Degrees > 180.0)
		{
			Degrees -= 360.0;
		}
		else if (Degrees <= -180.0)
		{
			Degrees += 360.0;
		}
		return Degrees;
	}
}

void FSoftwareFallbackGestureRecognizer::EmitGesture(FGenericApplicationMessageHandler& MessageHandler, FPlatformUserId PlatformUser, FInputDeviceId DeviceId, EGestureEvent GestureType, EGesturePhase Phase, const FVector2D& Delta) const
{
	switch (Phase)
	{
	case EGesturePhase::Started:
		MessageHandler.OnNativeGestureBegin(GestureType, Delta, 0.0f, false, PlatformUser, DeviceId);
		break;
	case EGesturePhase::Update:
		MessageHandler.OnNativeGestureUpdate(GestureType, Delta, 0.0f, false, PlatformUser, DeviceId);
		break;
	case EGesturePhase::Ended:
		MessageHandler.OnNativeGestureEnd(GestureType, Delta, 0.0f, false, PlatformUser, DeviceId);
		break;
	default:
		break;
	}
}

void FSoftwareFallbackGestureRecognizer::EndActiveSingleFinger(FGenericApplicationMessageHandler& MessageHandler, FPlatformUserId PlatformUser, FInputDeviceId DeviceId)
{
	if (SingleFingerState == ESingleFingerState::Panning)
	{
		EmitGesture(MessageHandler, PlatformUser, DeviceId, EGestureEvent::Pan, EGesturePhase::Ended, FVector2D::ZeroVector);
	}
	else if (SingleFingerState == ESingleFingerState::LongPressing)
	{
		EmitGesture(MessageHandler, PlatformUser, DeviceId, EGestureEvent::LongPress, EGesturePhase::Ended, FVector2D::ZeroVector);
	}
	SingleFingerIndex = INDEX_NONE;
}

void FSoftwareFallbackGestureRecognizer::ResetTouch(int32 TouchIndex)
{
	TouchPoints[TouchIndex] = FTouchPoint();
}

void FSoftwareFallbackGestureRecognizer::OnTouchStarted(int32 TouchIndex, const FVector2D& Location)
{
	if (TouchIndex < 0 || TouchIndex >= MaxTouchPoints)
	{
		return;
	}

	FTouchPoint& Touch = TouchPoints[TouchIndex];
	Touch = FTouchPoint();
	Touch.bActive = true;
	Touch.StartLocation = Location;
	Touch.CurrentLocation = Location;
	Touch.StartTime = FPlatformTime::Seconds();
}

void FSoftwareFallbackGestureRecognizer::OnTouchMoved(int32 TouchIndex, const FVector2D& Location)
{
	if (TouchIndex < 0 || TouchIndex >= MaxTouchPoints)
	{
		return;
	}

	FTouchPoint& Touch = TouchPoints[TouchIndex];
	if (!Touch.bActive)
	{
		return;
	}

	Touch.CurrentLocation = Location;
	if (!Touch.bMovedBeyondTap && FVector2D::Distance(Location, Touch.StartLocation) > TapMaxTravel)
	{
		Touch.bMovedBeyondTap = true;
	}
}

void FSoftwareFallbackGestureRecognizer::OnTouchEnded(int32 TouchIndex, const FVector2D& Location)
{
	if (TouchIndex < 0 || TouchIndex >= MaxTouchPoints)
	{
		return;
	}

	FTouchPoint& Touch = TouchPoints[TouchIndex];
	if (!Touch.bActive)
	{
		return;
	}

	// A touch can start and end within a single frame, so keep the recorded data: GenerateGestures
	// classifies the release (Tap/Flick/end) before clearing the slot.
	Touch.CurrentLocation = Location;
	Touch.EndTime = FPlatformTime::Seconds();
	Touch.bActive = false;
	Touch.bEndedPendingProcess = true;
}

void FSoftwareFallbackGestureRecognizer::GenerateGestures(FGenericApplicationMessageHandler& MessageHandler, FPlatformUserId PlatformUser)
{
	const FInputDeviceId DeviceId = IPlatformInputDeviceMapper::Get().GetPrimaryInputDeviceForUser(PlatformUser);
	const double CurrentTime = FPlatformTime::Seconds();

	// 1) Flush the previous frame's deferred discrete releases first, so each Tap/Flick press value was
	//    readable for exactly one frame (mirrors FIOSInputInterface::ProcessGestures).
	for (EGestureEvent ReleasedGesture : PendingReleases)
	{
		EmitGesture(MessageHandler, PlatformUser, DeviceId, ReleasedGesture, EGesturePhase::Ended, FVector2D::ZeroVector);
	}
	PendingReleases.Reset();

	// 2) Gather currently-active touches.
	int32 ActiveIndices[MaxTouchPoints];
	int32 ActiveCount = 0;
	for (int32 Index = 0; Index < MaxTouchPoints; ++Index)
	{
		if (TouchPoints[Index].bActive)
		{
			ActiveIndices[ActiveCount++] = Index;
		}
	}

	// 3) Two-finger gestures take priority over single-finger (mirrors Android GestureManager).
	if (ActiveCount >= 2)
	{
		// Mark every active touch as multi-touch so its eventual release isn't misread as a Tap.
		for (int32 ActiveIdx = 0; ActiveIdx < ActiveCount; ++ActiveIdx)
		{
			TouchPoints[ActiveIndices[ActiveIdx]].bConsumedByMultiTouch = true;
		}

		if (!bTwoFingerActive)
		{
			// A pan already under way keeps its own finger, as iOS pan does.
			if (SingleFingerState != ESingleFingerState::Panning)
			{
				EndActiveSingleFinger(MessageHandler, PlatformUser, DeviceId);
				SingleFingerState = ESingleFingerState::Suppressed;
			}

			bTwoFingerActive = true;
			TwoFingerIndexA = ActiveIndices[0];
			TwoFingerIndexB = ActiveIndices[1];
			PinchAnchorDistance = FVector2D::Distance(TouchPoints[TwoFingerIndexA].CurrentLocation, TouchPoints[TwoFingerIndexB].CurrentLocation);
			bPinchBegun = true;
			RotateLastAngleDegrees = AngleBetweenDegrees(TouchPoints[TwoFingerIndexA].CurrentLocation, TouchPoints[TwoFingerIndexB].CurrentLocation);
			RotateCumulativeDegrees = 0.0;
			bRotateBegun = false;

			EmitGesture(MessageHandler, PlatformUser, DeviceId, EGestureEvent::Magnify, EGesturePhase::Started, FVector2D::ZeroVector);
		}
		else
		{
			// If one of the tracked fingers lifted but two remain down, re-pick without breaking continuity.
			if (!TouchPoints[TwoFingerIndexA].bActive || !TouchPoints[TwoFingerIndexB].bActive)
			{
				TwoFingerIndexA = ActiveIndices[0];
				TwoFingerIndexB = ActiveIndices[1];
				PinchAnchorDistance = FVector2D::Distance(TouchPoints[TwoFingerIndexA].CurrentLocation, TouchPoints[TwoFingerIndexB].CurrentLocation);
				RotateLastAngleDegrees = AngleBetweenDegrees(TouchPoints[TwoFingerIndexA].CurrentLocation, TouchPoints[TwoFingerIndexB].CurrentLocation);
			}

			const FVector2D LocationA = TouchPoints[TwoFingerIndexA].CurrentLocation;
			const FVector2D LocationB = TouchPoints[TwoFingerIndexB].CurrentLocation;

			// Pinch: report this frame's span change as a log ratio, matching the device paths.
			const double CurrentDistance = FVector2D::Distance(LocationA, LocationB);
			double PinchAxisValue = 0.0;
			// Both ends need a real span; 0.0 is the neutral sample in log space.
			if (PinchAnchorDistance > MinPinchSpanPixels && CurrentDistance > MinPinchSpanPixels)
			{
				PinchAxisValue = UE::Input::PinchSpanRatioToAxisValue(CurrentDistance / PinchAnchorDistance);
			}
			PinchAnchorDistance = CurrentDistance;
			EmitGesture(MessageHandler, PlatformUser, DeviceId, EGestureEvent::Magnify, EGesturePhase::Update, FVector2D(PinchAxisValue, 0.0));

			// Rotate: accumulate signed degrees, beginning only once the slop is exceeded.
			const double CurrentAngle = AngleBetweenDegrees(LocationA, LocationB);
			RotateCumulativeDegrees += WrapAngleDegrees(CurrentAngle - RotateLastAngleDegrees);
			RotateLastAngleDegrees = CurrentAngle;
			if (!bRotateBegun)
			{
				if (FMath::Abs(RotateCumulativeDegrees) >= RotationSlopDegrees)
				{
					bRotateBegun = true;
					EmitGesture(MessageHandler, PlatformUser, DeviceId, EGestureEvent::Rotate, EGesturePhase::Started, FVector2D(RotateCumulativeDegrees, 0.0));
				}
			}
			else
			{
				EmitGesture(MessageHandler, PlatformUser, DeviceId, EGestureEvent::Rotate, EGesturePhase::Update, FVector2D(RotateCumulativeDegrees, 0.0));
			}
		}
	}
	else if (bTwoFingerActive)
	{
		// Dropped below two fingers: end the two-finger gestures.
		if (bPinchBegun)
		{
			EmitGesture(MessageHandler, PlatformUser, DeviceId, EGestureEvent::Magnify, EGesturePhase::Ended, FVector2D::ZeroVector);
		}
		if (bRotateBegun)
		{
			EmitGesture(MessageHandler, PlatformUser, DeviceId, EGestureEvent::Rotate, EGesturePhase::Ended, FVector2D(RotateCumulativeDegrees, 0.0));
		}
		bTwoFingerActive = false;
		bPinchBegun = false;
		bRotateBegun = false;
		TwoFingerIndexA = INDEX_NONE;
		TwoFingerIndexB = INDEX_NONE;
		// Don't start a single-finger gesture from the leftover finger; wait for a full lift. A pan
		// that survived the two-finger gesture keeps its own.
		if (SingleFingerState != ESingleFingerState::Panning)
		{
			SingleFingerState = ESingleFingerState::Suppressed;
		}
	}

	// 4) Single-finger gestures, plus a pan that carried through a two-finger gesture.
	const bool bPanLatched = SingleFingerState == ESingleFingerState::Panning
		&& SingleFingerIndex != INDEX_NONE
		&& TouchPoints[SingleFingerIndex].bActive;
	if (bPanLatched || (!bTwoFingerActive && ActiveCount == 1 && SingleFingerState != ESingleFingerState::Suppressed))
	{
		const int32 Index = bPanLatched ? SingleFingerIndex : ActiveIndices[0];
		FTouchPoint& Touch = TouchPoints[Index];

		if (SingleFingerState == ESingleFingerState::None)
		{
			SingleFingerState = ESingleFingerState::Tracking;
			SingleFingerIndex = Index;
			PanLastLocation = Touch.StartLocation;
		}

		if (SingleFingerIndex == Index)
		{
			switch (SingleFingerState)
			{
			case ESingleFingerState::Tracking:
				if (Touch.bMovedBeyondTap)
				{
					SingleFingerState = ESingleFingerState::Panning;
					// Pan delta is last-minus-current to match the platform native convention (Android
					// onScroll distanceX/Y): dragging right/down yields negative deltas.
					EmitGesture(MessageHandler, PlatformUser, DeviceId, EGestureEvent::Pan, EGesturePhase::Started, PanLastLocation - Touch.CurrentLocation);
					PanLastLocation = Touch.CurrentLocation;
					PanStartLocation = Touch.CurrentLocation;
					PanStartTime = CurrentTime;
				}
				else if ((CurrentTime - Touch.StartTime) >= LongPressSeconds)
				{
					SingleFingerState = ESingleFingerState::LongPressing;
					EmitGesture(MessageHandler, PlatformUser, DeviceId, EGestureEvent::LongPress, EGesturePhase::Started, Touch.CurrentLocation);
				}
				break;

			case ESingleFingerState::Panning:
				EmitGesture(MessageHandler, PlatformUser, DeviceId, EGestureEvent::Pan, EGesturePhase::Update, PanLastLocation - Touch.CurrentLocation);
				PanLastLocation = Touch.CurrentLocation;
				break;

			case ESingleFingerState::LongPressing:
				if (Touch.bMovedBeyondTap)
				{
					// Escalate rather than treat the long press as terminal, so a drag out of it can
					// still pan and flick as it does on iOS.
					EmitGesture(MessageHandler, PlatformUser, DeviceId, EGestureEvent::LongPress, EGesturePhase::Ended, FVector2D::ZeroVector);
					SingleFingerState = ESingleFingerState::Panning;
					EmitGesture(MessageHandler, PlatformUser, DeviceId, EGestureEvent::Pan, EGesturePhase::Started, PanLastLocation - Touch.CurrentLocation);
					PanLastLocation = Touch.CurrentLocation;
					PanStartLocation = Touch.CurrentLocation;
					PanStartTime = CurrentTime;
				}
				else
				{
					EmitGesture(MessageHandler, PlatformUser, DeviceId, EGestureEvent::LongPress, EGesturePhase::Update, Touch.CurrentLocation);
				}
				break;

			default:
				break;
			}
		}
	}

	// 5) Process touches that ended since the last frame.
	for (int32 Index = 0; Index < MaxTouchPoints; ++Index)
	{
		FTouchPoint& Touch = TouchPoints[Index];
		if (!Touch.bEndedPendingProcess)
		{
			continue;
		}

		const bool bWasSingleFingerPrimary = (Index == SingleFingerIndex);
		if (bWasSingleFingerPrimary && SingleFingerState == ESingleFingerState::Panning)
		{
			// A fast pan release is a Flick (one-shot).
			const double Duration = Touch.EndTime - PanStartTime;
			const FVector2D Travel = Touch.CurrentLocation - PanStartLocation;
			const double Speed = Travel.Size() / FMath::Max(Duration, UE_DOUBLE_KINDA_SMALL_NUMBER);
			if (Duration < FlickMaxSeconds && Travel.SizeSquared() > FlickMinTravelSquared && Speed > FlickMinSpeed)
			{
				// Angle convention matches FGestureRecognizer: right=0, up=90, left=180, down=270.
				const double Angle = FRotator::ClampAxis(static_cast<float>(FMath::RadiansToDegrees(FMath::Atan2(-Travel.Y, Travel.X))));
				EmitGesture(MessageHandler, PlatformUser, DeviceId, EGestureEvent::Flick, EGesturePhase::Started, FVector2D(Angle, Speed));
				PendingReleases.Add(EGestureEvent::Flick);
			}
			EmitGesture(MessageHandler, PlatformUser, DeviceId, EGestureEvent::Pan, EGesturePhase::Ended, FVector2D::ZeroVector);
		}
		else if (bWasSingleFingerPrimary && SingleFingerState == ESingleFingerState::LongPressing)
		{
			EmitGesture(MessageHandler, PlatformUser, DeviceId, EGestureEvent::LongPress, EGesturePhase::Ended, FVector2D::ZeroVector);
		}
		else if (!Touch.bConsumedByMultiTouch && SingleFingerState != ESingleFingerState::Suppressed)
		{
			// A touch that never escalated and wasn't part of a multi-touch gesture: a Tap if quick and still.
			const double Duration = Touch.EndTime - Touch.StartTime;
			if (!Touch.bMovedBeyondTap && Duration <= TapMaxSeconds)
			{
				EmitGesture(MessageHandler, PlatformUser, DeviceId, EGestureEvent::Tap, EGesturePhase::Started, Touch.CurrentLocation);
				PendingReleases.Add(EGestureEvent::Tap);
			}
		}

		if (bWasSingleFingerPrimary)
		{
			SingleFingerState = (ActiveCount > 0) ? ESingleFingerState::Suppressed : ESingleFingerState::None;
			SingleFingerIndex = INDEX_NONE;
		}

		ResetTouch(Index);
	}

	// 6) Once every finger is up, the next touch starts fresh. Flushing here keeps a release lost to
	// a recycled touch slot from stranding an unfinished gesture.
	if (ActiveCount == 0)
	{
		EndActiveSingleFinger(MessageHandler, PlatformUser, DeviceId);
		SingleFingerState = ESingleFingerState::None;
	}
}
