// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SKeyboardInputWidget.h"

#if !UE_BUILD_SHIPPING

#include "HAL/PlatformTime.h"
#include "InputCoreTypes.h"
#include "OnScreenInputState.h"
#include "OnScreenInputsStyle.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"

// -----------------------------------------------------------------------------
// Layout constants
// -----------------------------------------------------------------------------
namespace SKeyboardInputWidgetPrivate
{
	// Top/bottom padding as fractions of local HEIGHT.
	constexpr float TopPadY    = 0.03f;
	constexpr float BottomPadY = 0.03f;
	// Left/right padding as a fraction of local WIDTH.
	constexpr float SidePadX   = 0.02f;

	// Keycap dimensions in pixels — fixed so keycaps look consistent regardless
	// of how large the panel is.  Height is the row height; width scales with
	// label length via the font measure service.
	constexpr float KeyCapHeight       = 30.0f;
	constexpr float KeyCapMinWidth     = 30.0f;
	constexpr float KeyCapHorizontalPad = 6.0f;  // pixels of internal padding either side of the label
	constexpr float KeyCapCornerRadius = 4.0f;
	constexpr float KeyCapSpacingX     = 4.0f;
	constexpr float KeyCapSpacingY     = 4.0f;
	constexpr float KeyCapFontSize     = 13.0f;
	/** Pixel offset for the dark drop shadow drawn behind the label — always +1/+1. */
	constexpr float KeyCapShadowOffset = 1.0f;
}

using namespace SKeyboardInputWidgetPrivate;

// -----------------------------------------------------------------------------
// Key label remap
// -----------------------------------------------------------------------------

FString SKeyboardInputWidget::GetKeyCapLabel(const FKey& Key)
{
	// GetDisplayName(false) returns short names for most keys, but a handful
	// come back wordier than we want on a small keycap.  Explicit remap for
	// the worst offenders; everything else falls through to the engine name.
	if      (Key == EKeys::SpaceBar)     { return TEXT("Space"); }
	else if (Key == EKeys::LeftShift)    { return TEXT("LShift"); }
	else if (Key == EKeys::RightShift)   { return TEXT("RShift"); }
	else if (Key == EKeys::LeftControl)  { return TEXT("LCtrl"); }
	else if (Key == EKeys::RightControl) { return TEXT("RCtrl"); }
	else if (Key == EKeys::LeftAlt)      { return TEXT("LAlt"); }
	else if (Key == EKeys::RightAlt)     { return TEXT("RAlt"); }
	else if (Key == EKeys::BackSpace)    { return TEXT("Bksp"); }
	else if (Key == EKeys::Escape)       { return TEXT("Esc"); }
	else if (Key == EKeys::CapsLock)     { return TEXT("Caps"); }
	else if (Key == EKeys::Enter)        { return TEXT("Enter"); }
	else if (Key == EKeys::Tab)          { return TEXT("Tab"); }
	else if (Key == EKeys::Up)           { return TEXT("Up"); }
	else if (Key == EKeys::Down)         { return TEXT("Down"); }
	else if (Key == EKeys::Left)         { return TEXT("Left"); }
	else if (Key == EKeys::Right)        { return TEXT("Right"); }

	return Key.GetDisplayName(/*bLongDisplayName=*/false).ToString();
}

// -----------------------------------------------------------------------------
// Construct / size
// -----------------------------------------------------------------------------

void SKeyboardInputWidget::Construct(const FArguments& InArgs)
{
	State = InArgs._State;
	check(State);
}

FVector2D SKeyboardInputWidget::ComputeDesiredSize(float) const
{
	// The panel drives the actual rect; return a modest hint so autolayout
	// gives us something reasonable if used stand-alone.
	return FVector2D(300.0, 260.0);
}

// -----------------------------------------------------------------------------
// OnPaint
// -----------------------------------------------------------------------------

int32 SKeyboardInputWidget::OnPaint(
	const FPaintArgs& /*Args*/,
	const FGeometry& AllottedGeometry,
	const FSlateRect& /*MyCullingRect*/,
	FSlateWindowElementList& OutDrawElements,
	const int32 LayerId,
	const FWidgetStyle& /*InWidgetStyle*/,
	bool /*bParentEnabled*/) const
{
	if (!State)
	{
		return LayerId;
	}

	BrushScratch.Reset();

	const FOnScreenInputsStyle& Style = FOnScreenInputsStyle::Get();
	const FVector2f LocalSizeD = AllottedGeometry.GetLocalSize();
	const FVector2f LocalSize(static_cast<float>(LocalSizeD.X), static_cast<float>(LocalSizeD.Y));

	// "Regular" face — NOT "Bold": the Bold typeface isn't reliably staged in
	// cooked clients and renders as empty glyphs (invisible text).  Regular is
	// always available (it's the engine default).  Legibility instead comes
	// from a dark drop-shadow behind white text (drawn below).
	const FSlateFontInfo Font = FCoreStyle::GetDefaultFontStyle("Regular", KeyCapFontSize);

	// Layout anchors — top-left of the writable region.
	const float LeftPx  = SidePadX * LocalSize.X;
	const float RightPx = LocalSize.X - SidePadX * LocalSize.X;
	const float TopPx   = TopPadY   * LocalSize.Y;

	// Time base for release-linger fade — MUST match FPlatformTime::Seconds()
	// used by the processor when stamping FOnScreenInputState::ReleaseTime, or
	// alpha will drift.
	const double Now       = FPlatformTime::Seconds();
	// Style guarantees KeyboardLingerDuration >= MinDurationSec (see
	// FOnScreenInputsStyle::ReloadFromConfig post-parse clamps), so no local
	// clamp is needed here — this widget's paint math and the manager's
	// eviction pass use the exact same value.
	const double LingerSec = static_cast<double>(Style.KeyboardLingerDuration);

	using namespace OnScreenInputsDraw;

	int32 Layer = LayerId;

	// Current pen position — walks left-to-right, wraps to the next row when
	// the next keycap would exceed the right edge.
	float PenX = LeftPx;
	float PenY = TopPx;

	// PressedKeyOrder is keyboard-only by construction (see processor).  Draw
	// caps in the order they were pressed so held + fading keys appear stably.
	for (const FKey& Key : State->PressedKeyOrder)
	{
		const FString Label = GetKeyCapLabel(Key);

		// Measure once — width follows label length; height stays fixed.
		const FVector2f TextSize = MeasureText(Label, Font);
		const float CapWidth = FMath::Max(KeyCapMinWidth, TextSize.X + KeyCapHorizontalPad * 2.f);

		// Wrap if this cap wouldn't fit on the current row.  Bail out entirely
		// if we've run off the bottom — better than clipping caps mid-row.
		if (PenX + CapWidth > RightPx)
		{
			PenX = LeftPx;
			PenY += KeyCapHeight + KeyCapSpacingY;
		}
		if (PenY + KeyCapHeight > LocalSize.Y - BottomPadY * LocalSize.Y)
		{
			break;
		}

		const bool bHeld = State->PressedKeys.Contains(Key);

		// Fade alpha for the linger path.  A HELD key has no ReleaseTime entry
		// (processor removes any stamp on re-press) and stays at full alpha.
		// A key not in PressedKeys but with no ReleaseTime is an anomaly (for
		// example, an ordering glitch during map load). Such an entry renders at
		// full alpha rather than being skipped, so the key stays visible instead
		// of silently disappearing from the strip. PruneKeyboardLinger only
		// evicts stamped entries, so this state persists until the state object
		// is recreated.
		float Alpha = 1.f;
		if (!bHeld)
		{
			if (const double* StampPtr = State->ReleaseTime.Find(Key))
			{
				const double Elapsed = Now - *StampPtr;
				Alpha = static_cast<float>(FMath::Clamp(1.0 - Elapsed / LingerSec, 0.0, 1.0));
			}
			// else: no stamp — leave Alpha at 1.f (draw at full brightness).
		}

		const FVector2f CapTL(PenX, PenY);
		const FVector2f CapSize(CapWidth, KeyCapHeight);
		const FVector2f CapCenter(PenX + CapWidth * 0.5f, PenY + KeyCapHeight * 0.5f);

		// The keycap OUTLINE always uses the neutral outline color (the same
		// gray the gamepad and mouse panels use for element borders), so the
		// keyboard reads consistently with them.  The green PressedColor is
		// reserved for the FILL, which is what signals "held" — matching the
		// gamepad/mouse convention where the fill (not the border) turns green
		// on press.  On release the outline (and label) fade out over the
		// linger window.
		const float OutlineAlpha = bHeld ? 1.f : Alpha;
		FLinearColor OutlineColor = Style.OutlineColor;
		OutlineColor.A *= OutlineAlpha;

		if (bHeld)
		{
			FilledRoundedRect(OutDrawElements, Layer, AllottedGeometry, BrushScratch,
				CapTL, CapSize, KeyCapCornerRadius, Style.PressedColor);
		}

		RoundedRectOutline(OutDrawElements, Layer + 1, AllottedGeometry,
			CapTL, CapSize, KeyCapCornerRadius, OutlineColor, Style.LineThickness);

		// Label — WHITE text with a dark drop-shadow, faded uniformly by the
		// linger alpha for released caps.  White reads well against both the
		// green fill (held) and any game scene showing through the outline
		// (fading), and the shadow gives crisp separation from the background.
		FLinearColor TextColor(1.f, 1.f, 1.f, bHeld ? 1.f : Alpha);
		FLinearColor ShadowColor(0.f, 0.f, 0.f, bHeld ? 0.85f : 0.85f * Alpha);

		const FVector2f ShadowCenter(
			CapCenter.X + KeyCapShadowOffset,
			CapCenter.Y + KeyCapShadowOffset);

		// Shadow first (Layer+2) so text (Layer+3) sits on top of it.
		CenteredText(OutDrawElements, Layer + 2, AllottedGeometry,
			ShadowCenter, Label, Font, ShadowColor);
		CenteredText(OutDrawElements, Layer + 3, AllottedGeometry,
			CapCenter, Label, Font, TextColor);

		PenX += CapWidth + KeyCapSpacingX;
	}

	return Layer + 4;
}

#endif // !UE_BUILD_SHIPPING
