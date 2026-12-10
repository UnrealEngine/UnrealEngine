// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#if !UE_BUILD_SHIPPING

#include "Math/Color.h"

/**
 * Visual / sizing configuration for the OnScreenInputs debug overlay.
 *
 * Compiled-in defaults: the ONSCREENINPUTS_DEFAULT_* #define block below covers
 * the sizing / timing values.  The Anchor and the five FLinearColor members use
 * inline literal initializers because those types can't be macro-fied cleanly —
 * edit them at the member declarations to change their defaults.
 *
 * Override at process start: place an [OnScreenInputs] section in
 * DefaultEngine.ini (or any ini merged into GEngineIni).  Values in
 * GameUserSettings.ini are NOT read — only GEngineIni is consulted in
 * ReloadFromConfig().
 *
 * Reload semantics: Get() lazily initializes a const singleton on first access
 * and never refreshes; changing an ini value requires a process restart.
 *
 * NOTE: this file is scoped to !UE_BUILD_SHIPPING and is never referenced from
 * shipping code paths.
 */

// Compile-time defaults.  Values here are the fallbacks when no ini override
// is provided for the corresponding [OnScreenInputs] key.
#define ONSCREENINPUTS_DEFAULT_OVERLAY_WIDTH       420.0f
#define ONSCREENINPUTS_DEFAULT_OVERLAY_HEIGHT      345.0f
#define ONSCREENINPUTS_DEFAULT_LINE_THICKNESS      1.5f
#define ONSCREENINPUTS_DEFAULT_TRAIL_DURATION      1.0f    // seconds
// How long a released keyboard keycap stays visible (fading outline) after
// the fill drops.  Matches the stick trail duration by default.
#define ONSCREENINPUTS_DEFAULT_KEYBOARD_LINGER     1.0f    // seconds
// Width in Slate units of the mouse column on the right of the KBM panel.
// Wider silhouette reads better at overlay sizes; keyboard fills the rest.
#define ONSCREENINPUTS_DEFAULT_MOUSE_COLUMN_WIDTH  180.0f
// Default: draw a translucent black panel behind the widgets so pressed-state
// green stands out against bright / high-contrast game scenes.  Alpha is
// deliberately low — see FOnScreenInputsStyle::BackgroundColor default.
#define ONSCREENINPUTS_DEFAULT_SHOW_BACKGROUND     true
#define ONSCREENINPUTS_DEFAULT_CORNER_PADDING      16.0f

/** Which viewport corner the overlay anchors to. */
enum class EOnScreenInputsCorner : uint8
{
	TopLeft,
	TopRight,
	BottomLeft,
	BottomRight,
};

/** Runtime-configurable style values shared by every OnScreenInputs widget. */
struct FOnScreenInputsStyle
{
	/** Widget dimensions in Slate logical units (DPI-independent). */
	float OverlayWidth  = ONSCREENINPUTS_DEFAULT_OVERLAY_WIDTH;
	float OverlayHeight = ONSCREENINPUTS_DEFAULT_OVERLAY_HEIGHT;

	/** Distance in Slate units from the anchored viewport corner. */
	float CornerPadding = ONSCREENINPUTS_DEFAULT_CORNER_PADDING;

	/**
	 * Which viewport corner the overlay pins to.  Default: bottom-right.
	 * Configure via ini as one of: TopLeft, TopRight, BottomLeft, BottomRight
	 * (case-insensitive).
	 */
	EOnScreenInputsCorner Anchor = EOnScreenInputsCorner::BottomRight;

	/** Thickness for every outline / trail draw. */
	float LineThickness = ONSCREENINPUTS_DEFAULT_LINE_THICKNESS;

	/** Seconds of stick history retained for the trail effect. */
	float TrailDuration = ONSCREENINPUTS_DEFAULT_TRAIL_DURATION;

	/** Seconds a released keyboard keycap remains rendered (fading outline). */
	float KeyboardLingerDuration = ONSCREENINPUTS_DEFAULT_KEYBOARD_LINGER;

	/** Fixed width of the mouse column in the KBM panel, in Slate logical units (DPI-independent). */
	float MouseColumnWidth = ONSCREENINPUTS_DEFAULT_MOUSE_COLUMN_WIDTH;

	/** Draw a translucent panel behind the widgets to improve readability. */
	bool bShowBackground = ONSCREENINPUTS_DEFAULT_SHOW_BACKGROUND;

	// ------- Colors -------

	/** Body outline / unpressed element outline. */
	FLinearColor OutlineColor      = FLinearColor(0.60f, 0.60f, 0.60f, 0.60f);

	/** Any pressed / active element (buttons, bumpers, triggers when fully engaged). */
	FLinearColor PressedColor      = FLinearColor(0.10f, 1.00f, 0.10f, 0.90f);

	/** Analog fill color for triggers and touchpad flashes. */
	FLinearColor AnalogFillColor   = FLinearColor(0.05f, 0.85f, 0.05f, 0.75f);

	/** Fading thumbstick trail. */
	FLinearColor TrailColor        = FLinearColor(0.10f, 1.00f, 0.10f, 0.45f);

	/** Optional translucent background panel. */
	FLinearColor BackgroundColor   = FLinearColor(0.00f, 0.00f, 0.00f, 0.35f);

	/**
	 * Populate this struct from [OnScreenInputs] in GEngineIni. Missing keys keep
	 * the compiled-in defaults; invalid values are sanitized and sizes/timings
	 * are clamped to safe minimums. Public callers may invoke this on a mutable
	 * instance to reload configuration.
	 */
	INPUTDEBUGGING_API void ReloadFromConfig();

	/**
	 * Process-wide singleton accessor. Lazily loads from config on first access
	 * via a function-local static and returns the same const reference thereafter.
	 */
	INPUTDEBUGGING_API static const FOnScreenInputsStyle& Get();
};

#endif // !UE_BUILD_SHIPPING
