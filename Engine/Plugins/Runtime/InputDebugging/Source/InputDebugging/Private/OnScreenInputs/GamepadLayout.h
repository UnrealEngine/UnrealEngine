// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#if !UE_BUILD_SHIPPING

/**
 * Layout and input-tuning data for the gamepad debug overlay.
 *
 * All coordinates are normalized [0, 1] against the widget's local size, with
 * the origin at the top-left (Slate convention: +Y down). The widget is designed
 * around the overlay's approximate gamepad-panel aspect ratio; the paint code
 * scales these values by AllottedGeometry.GetLocalSize() every frame.
 *
 * Convention: sizes named "*Size" are (width, height) full extents; positions
 * named "*Center" are the geometric center of the element.
 *
 * The body outline is authored as the RIGHT HALF ONLY, top-center → bottom-center
 * going clockwise.  The full closed loop is produced at paint time by mirroring
 * across x = 0.5 — this guarantees perfect left/right symmetry and halves the
 * data.  Mirror endpoints (first and last point of RightHalf) sit exactly on the
 * axis and must not be duplicated on the mirrored side; the mirror loop lives
 * inline in SGamepadInputWidget::DrawBodyOutline (see the .cpp) and skips the
 * two endpoint indices when building the reverse pass.
 */
namespace OnScreenInputs::GamepadLayout
{
	/** Simple constexpr-safe 2D point. Avoids FVector2f's non-constexpr constructor. */
	struct FLayoutPoint
	{
		float X;
		float Y;
	};

	// -----------------------------------------------------------------------
	// Body outline — RIGHT HALF, top-center clockwise to bottom-center.
	// -----------------------------------------------------------------------
	// Endpoints (index 0 and index Num-1) lie exactly on the mirror axis (X=0.5).
	// Interior points are mirrored to produce the left half of the silhouette.
	inline constexpr FLayoutPoint BodyOutlineRightHalf[] =
	{
		// Top edge — from center, following the top of the body over the touchpad
		{ 0.500f, 0.265f }, // 0: top-center (axis point)
		{ 0.560f, 0.265f },
		{ 0.610f, 0.270f },
		{ 0.660f, 0.278f },
		{ 0.705f, 0.288f },

		// Curve out toward the right shoulder (bumper sits above here)
		{ 0.750f, 0.300f },
		{ 0.790f, 0.315f },
		{ 0.825f, 0.332f },
		{ 0.855f, 0.352f },
		{ 0.880f, 0.378f },

		// Right side going down
		{ 0.900f, 0.410f },
		{ 0.918f, 0.450f },
		{ 0.930f, 0.495f },
		{ 0.938f, 0.540f },
		{ 0.940f, 0.585f },

		// Start of the right grip curve
		{ 0.938f, 0.630f },
		{ 0.932f, 0.675f },
		{ 0.920f, 0.720f },
		{ 0.905f, 0.760f },
		{ 0.885f, 0.795f },

		// Grip bottom-right — the widest / lowest point on this side
		{ 0.858f, 0.825f },
		{ 0.822f, 0.848f },
		{ 0.780f, 0.860f },
		{ 0.735f, 0.862f },
		{ 0.685f, 0.855f },

		// Curve back in toward the waist
		{ 0.640f, 0.838f },
		{ 0.600f, 0.815f },
		{ 0.568f, 0.788f },
		{ 0.540f, 0.760f },
		{ 0.518f, 0.735f },

		{ 0.500f, 0.720f }, // last: bottom-center (axis point)
	};
	inline constexpr int32 BodyOutlineRightHalfNum =
		sizeof(BodyOutlineRightHalf) / sizeof(BodyOutlineRightHalf[0]);

	// -----------------------------------------------------------------------
	// Touchpad (PS controllers only) — straight-rect OUTLINE at top-center of
	// the body.  TouchpadCornerRadius shapes only the PRESSED interior fill;
	// the visible boundary is a 5-point axis-aligned polyline (same convention
	// as the bumpers and triggers below).
	// -----------------------------------------------------------------------
	inline constexpr FLayoutPoint TouchpadCenter = { 0.500f, 0.310f };
	inline constexpr FLayoutPoint TouchpadSize   = { 0.160f, 0.070f };
	inline constexpr float       TouchpadCornerRadius = 0.008f;

	/** Small dot rendered at the touched (X, Y) position while _Touched is true. */
	inline constexpr float TouchpadTouchDotRadius = 0.010f;

	// -----------------------------------------------------------------------
	// Special buttons — small circles below the touchpad.
	// -----------------------------------------------------------------------
	inline constexpr FLayoutPoint SpecialLeftCenter  = { 0.420f, 0.410f }; // View / Share
	inline constexpr FLayoutPoint SpecialRightCenter = { 0.580f, 0.410f }; // Menu / Options
	inline constexpr float       SpecialButtonRadius = 0.014f;

	// -----------------------------------------------------------------------
	// D-pad — plus of 4 rectangles on the left side.
	// -----------------------------------------------------------------------
	inline constexpr FLayoutPoint DPadCenter    = { 0.240f, 0.450f };
	// Arm size is (perpendicular thickness, parallel length). Horizontal arms
	// swap these dimensions in the paint code.
	inline constexpr FLayoutPoint DPadArmSize   = { 0.032f, 0.060f };
	// Distance in normalized units from the D-pad center to the CENTER of each
	// arm, expressed in normalized units resolved against widget height in the
	// paint code. Arm thickness resolves against width, so the pixel-space inner
	// edge depends on both axes. See SGamepadInputWidget::DrawDPad for layout.
	inline constexpr float        DPadArmOffset = 0.048f;

	// -----------------------------------------------------------------------
	// Face buttons — diamond of 4 circles on the right side.
	// -----------------------------------------------------------------------
	inline constexpr FLayoutPoint FaceButtonsCenter = { 0.790f, 0.450f };
	inline constexpr float        FaceButtonRadius  = 0.024f;
	inline constexpr float        FaceButtonSpread  = 0.052f; // distance from diamond center to each button center

	// -----------------------------------------------------------------------
	// Thumbsticks — symmetric side-by-side, bottom-center.
	// -----------------------------------------------------------------------
	inline constexpr FLayoutPoint LeftStickCenter  = { 0.400f, 0.610f };
	inline constexpr FLayoutPoint RightStickCenter = { 0.600f, 0.610f };
	inline constexpr float StickOuterRadius = 0.075f;  // outer ring
	inline constexpr float StickInnerRadius = 0.038f;  // filled cap

	/** Maximum per-axis inner-dot deflection from the stick center; diagonals may exceed this radially. */
	inline constexpr float StickDeflectionRadius = StickOuterRadius - StickInnerRadius;

	/** Minimum |delta| between successive analog samples to append a trail point. */
	inline constexpr float StickTrailMoveThreshold = 0.005f;

	// -----------------------------------------------------------------------
	// Bumpers (LB / RB) — straight-rect OUTLINES sitting on top of the body
	// shoulders.  BumperCornerRadius below shapes only the PRESSED interior
	// fill; the outline itself is drawn with a 5-point axis-aligned polyline.
	// -----------------------------------------------------------------------
	inline constexpr FLayoutPoint LeftBumperCenter  = { 0.185f, 0.205f };
	inline constexpr FLayoutPoint RightBumperCenter = { 0.815f, 0.205f };
	inline constexpr FLayoutPoint BumperSize        = { 0.180f, 0.055f };
	inline constexpr float        BumperCornerRadius = 0.014f;

	// -----------------------------------------------------------------------
	// Triggers (LT / RT) — tall straight-rect outlines above the bumpers,
	// extending toward the top.  TriggerCornerRadius shapes the analog-fill
	// interior only; the visible border is a 5-point axis-aligned polyline.
	// -----------------------------------------------------------------------
	inline constexpr FLayoutPoint LeftTriggerCenter  = { 0.230f, 0.075f };
	inline constexpr FLayoutPoint RightTriggerCenter = { 0.770f, 0.075f };
	inline constexpr FLayoutPoint TriggerSize        = { 0.075f, 0.135f };
	inline constexpr float        TriggerCornerRadius = 0.028f;

	/** Analog trigger threshold — treated as "fully engaged" at or above this value. */
	inline constexpr float TriggerFullyPressedThreshold = 0.95f;

} // namespace OnScreenInputs::GamepadLayout

#endif // !UE_BUILD_SHIPPING
