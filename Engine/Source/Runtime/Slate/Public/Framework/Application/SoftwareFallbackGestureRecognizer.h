// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Array.h"
#include "GenericPlatform/GenericApplicationMessageHandler.h"
#include "HAL/Platform.h"
#include "InputCoreTypes.h"
#include "Math/Vector2D.h"

class FGenericApplicationMessageHandler;

/**
 * Software fallback gesture recognizer: used when no platform native recognizer is active - desktop,
 * editor/PIE mobile preview driven by mouse-as-touch, or when the native one is disabled. It is NOT a
 * native implementation; it detects the same gestures in software from the Slate touch stream and emits
 * the native OnNativeGesture* API, so the same input paths run as on a real device. This is distinct
 * from the legacy FGestureRecognizer / FGestureDetector, which emit the older gesture-key / OnTouchGesture API.
 *
 * Owned per-FSlateUser. Touch events are recorded by OnTouch*; all detection and emission happen in
 * GenerateGestures once per frame (mirrors FGestureDetector), which keeps the one-frame deferred
 * release of the discrete gestures (Tap/Flick) reliable. Mouse-as-touch produces a single touch, so
 * only single-finger gestures (Pan/Tap/LongPress/Flick) are reachable by mouse; Pinch/Rotate require
 * a real multi-touch device.
 */
class FSoftwareFallbackGestureRecognizer
{
public:
	/** Max travel (screen px) within which a quick press+release is treated as a Tap rather than a Pan. */
	static SLATE_API float TapMaxTravel;
	/** Max press duration (seconds) for a Tap. */
	static SLATE_API double TapMaxSeconds;
	/** Hold duration (seconds) before a stationary touch becomes a LongPress. */
	static SLATE_API double LongPressSeconds;
	/** Min squared travel (screen px^2) of a pan for its release to count as a Flick. */
	static SLATE_API float FlickMinTravelSquared;
	/** Max pan duration (seconds) for its release to count as a Flick. */
	static SLATE_API double FlickMaxSeconds;
	/** Min release speed (screen px/sec) for a Flick. */
	static SLATE_API float FlickMinSpeed;
	/** Rotation (degrees) that two fingers must turn before a Rotate gesture begins. */
	static SLATE_API float RotationSlopDegrees;

	SLATE_API void OnTouchStarted(int32 TouchIndex, const FVector2D& Location);
	SLATE_API void OnTouchMoved(int32 TouchIndex, const FVector2D& Location);
	SLATE_API void OnTouchEnded(int32 TouchIndex, const FVector2D& Location);

	/** Detects gestures from the recorded touch state and emits OnNativeGesture* for the given user. */
	SLATE_API void GenerateGestures(FGenericApplicationMessageHandler& MessageHandler, FPlatformUserId PlatformUser);

private:
	static constexpr int32 MaxTouchPoints = EKeys::NUM_TOUCH_KEYS;

	/** Recorded state for one touch slot. Kept until GenerateGestures consumes the release. */
	struct FTouchPoint
	{
		bool bActive = false;
		bool bEndedPendingProcess = false;
		bool bMovedBeyondTap = false;
		bool bConsumedByMultiTouch = false;
		FVector2D StartLocation = FVector2D::ZeroVector;
		FVector2D CurrentLocation = FVector2D::ZeroVector;
		double StartTime = 0.0;
		double EndTime = 0.0;
	};

	/** Classification of the active single-finger interaction. */
	enum class ESingleFingerState : uint8
	{
		None,
		Tracking,      // touch down, not yet classified as Pan/LongPress
		Panning,
		LongPressing,
		Suppressed,    // ignore single-finger input until every finger lifts
	};

	void EmitGesture(FGenericApplicationMessageHandler& MessageHandler, FPlatformUserId PlatformUser, FInputDeviceId DeviceId, EGestureEvent GestureType, EGesturePhase Phase, const FVector2D& Delta) const;
	void EndActiveSingleFinger(FGenericApplicationMessageHandler& MessageHandler, FPlatformUserId PlatformUser, FInputDeviceId DeviceId);
	void ResetTouch(int32 TouchIndex);

	FTouchPoint TouchPoints[MaxTouchPoints];

	ESingleFingerState SingleFingerState = ESingleFingerState::None;
	int32 SingleFingerIndex = INDEX_NONE;
	FVector2D PanLastLocation = FVector2D::ZeroVector;
	/** Flick is judged from here, so a preceding LongPress doesn't disqualify it. */
	FVector2D PanStartLocation = FVector2D::ZeroVector;
	double PanStartTime = 0.0;

	bool bTwoFingerActive = false;
	int32 TwoFingerIndexA = INDEX_NONE;
	int32 TwoFingerIndexB = INDEX_NONE;
	bool bPinchBegun = false;
	bool bRotateBegun = false;
	double PinchAnchorDistance = 0.0;
	double RotateLastAngleDegrees = 0.0;
	double RotateCumulativeDegrees = 0.0;

	/** Discrete gestures (Tap/Flick) whose Ended phase is deferred one frame so the press is readable for a tick. */
	TArray<EGestureEvent, TInlineAllocator<2>> PendingReleases;
};
