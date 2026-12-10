// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SMouseInputWidget.h"

#if !UE_BUILD_SHIPPING

#include "HAL/PlatformTime.h"
#include "InputCoreTypes.h"
#include "OnScreenInputState.h"
#include "OnScreenInputsStyle.h"
#include "Rendering/DrawElements.h"

// -----------------------------------------------------------------------------
// Layout constants (normalized within the widget's local rect)
// -----------------------------------------------------------------------------
namespace SMouseInputWidgetPrivate
{
	// Widget aspect: tall column (~1 : 3).  These normalized values are scaled
	// by AllottedGeometry.GetLocalSize() at paint time.  We keep the mouse body
	// centered in the widget with a small horizontal margin so the outline
	// doesn't kiss the right edge of the panel.
	constexpr float BodyLeft   = 0.12f;
	constexpr float BodyRight  = 0.88f;
	constexpr float BodyTop    = 0.05f;
	constexpr float BodyBottom = 0.72f;    // silhouette narrows below this
	constexpr float BodyCornerRadiusY = 0.08f;  // as a fraction of local height

	// Split between LMB / RMB: horizontal seam at the top; vertical divider
	// down the middle of the button area.
	constexpr float ButtonSeamY = 0.34f;
	constexpr float ButtonMidX  = 0.50f;

	// Wheel band position + size below the button seam.
	constexpr float WheelCenterY = 0.44f;
	constexpr float WheelWidth   = 0.16f;
	constexpr float WheelHeight  = 0.075f;
	constexpr float WheelCornerRadiusY = 0.015f;

	// Scroll flash: brief tint after a wheel event; fades over this duration.
	constexpr float ScrollFlashDuration = 0.4f;

	// In the body layout the wheel band sits BELOW both LMB/RMB button
	// rects (see ButtonSeamY vs WheelCenterY below).  The band is not between
	// the buttons — the mouse silhouette is: buttons on top, wheel below the
	// button seam, then tail below the body.

	// "Tail" pill below the body — a small axis-aligned rounded-rect that
	// visually completes the mouse silhouette.  Doesn't actually curve; the
	// name is aspirational.
	constexpr float TailStartY = 0.72f;
	constexpr float TailEndY   = 0.94f;
	constexpr float TailWidth  = 0.10f;
}

using namespace SMouseInputWidgetPrivate;

// -----------------------------------------------------------------------------
// Construct / size
// -----------------------------------------------------------------------------

void SMouseInputWidget::Construct(const FArguments& InArgs)
{
	State = InArgs._State;
	check(State);
}

FVector2D SMouseInputWidget::ComputeDesiredSize(float) const
{
	// Desired size is only a hint; the parent layout drives our actual rect
	// (SOnScreenInputsOverlay wraps this in an SBox with a fixed override of
	// FOnScreenInputsStyle::MouseColumnWidth, default 180).  The hint just
	// keeps stand-alone / debug uses from being zero-sized.
	return FVector2D(90.0, 260.0);
}

// -----------------------------------------------------------------------------
// OnPaint
// -----------------------------------------------------------------------------

int32 SMouseInputWidget::OnPaint(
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

	// Corner radii (pixels).  We scale by LocalSize.Y — the widget is designed
	// as a tall column (parent width < height), and scaling the corner radius
	// with height keeps the visual proportion consistent as the overlay is
	// resized in the vertical dimension.
	const float BodyCornerPx  = BodyCornerRadiusY * LocalSize.Y;
	const float WheelCornerPx = WheelCornerRadiusY * LocalSize.Y;

	using namespace OnScreenInputsDraw;

	int32 Layer = LayerId;

	// -----------------------------------------------------------------
	// Body — rounded rect outline representing the mouse shell.
	// -----------------------------------------------------------------
	const FVector2f BodyTL = NormalizedToLocal(FVector2f(BodyLeft,  BodyTop),   LocalSize);
	const FVector2f BodyBR = NormalizedToLocal(FVector2f(BodyRight, BodyBottom), LocalSize);
	const FVector2f BodySize(BodyBR.X - BodyTL.X, BodyBR.Y - BodyTL.Y);

	RoundedRectOutline(OutDrawElements, Layer, AllottedGeometry,
		BodyTL, BodySize, BodyCornerPx, Style.OutlineColor, Style.LineThickness);
	++Layer;

	// -----------------------------------------------------------------
	// LMB / RMB — split the top half of the body along ButtonMidX.
	// Filled green when in PressedKeys, otherwise transparent.
	// -----------------------------------------------------------------
	const bool bLMB = State->PressedKeys.Contains(EKeys::LeftMouseButton);
	const bool bRMB = State->PressedKeys.Contains(EKeys::RightMouseButton);

	const FVector2f ButtonMid(NormalizedToLocal(FVector2f(ButtonMidX, 0.0f), LocalSize).X,
	                          NormalizedToLocal(FVector2f(0.0f, ButtonSeamY), LocalSize).Y);

	const FVector2f LmbTL = BodyTL;
	const FVector2f LmbSize(ButtonMid.X - BodyTL.X, ButtonMid.Y - BodyTL.Y);

	const FVector2f RmbTL(ButtonMid.X, BodyTL.Y);
	const FVector2f RmbSize(BodyBR.X - ButtonMid.X, ButtonMid.Y - BodyTL.Y);

	if (bLMB)
	{
		FilledRoundedRect(OutDrawElements, Layer, AllottedGeometry, BrushScratch,
			LmbTL, LmbSize, BodyCornerPx * 0.5f, Style.PressedColor);
	}
	if (bRMB)
	{
		FilledRoundedRect(OutDrawElements, Layer, AllottedGeometry, BrushScratch,
			RmbTL, RmbSize, BodyCornerPx * 0.5f, Style.PressedColor);
	}
	++Layer;

	// -----------------------------------------------------------------
	// Seam line separating LMB / RMB — thin horizontal line at ButtonSeamY
	// plus a short vertical divider from top to seam at ButtonMidX.
	// -----------------------------------------------------------------
	{
		TArray<FVector2f> Points;
		Points.Reserve(2);
		Points.Add(FVector2f(BodyTL.X, ButtonMid.Y));
		Points.Add(FVector2f(BodyBR.X, ButtonMid.Y));
		FSlateDrawElement::MakeLines(OutDrawElements, Layer, AllottedGeometry.ToPaintGeometry(),
			MoveTemp(Points), ESlateDrawEffect::None, Style.OutlineColor, /*bAntialias=*/ true, Style.LineThickness);
	}
	{
		TArray<FVector2f> Points;
		Points.Reserve(2);
		Points.Add(FVector2f(ButtonMid.X, BodyTL.Y + BodyCornerPx));
		Points.Add(FVector2f(ButtonMid.X, ButtonMid.Y));
		FSlateDrawElement::MakeLines(OutDrawElements, Layer, AllottedGeometry.ToPaintGeometry(),
			MoveTemp(Points), ESlateDrawEffect::None, Style.OutlineColor, /*bAntialias=*/ true, Style.LineThickness);
	}
	++Layer;

	// -----------------------------------------------------------------
	// Wheel — small rounded rect BELOW the button seam (see layout note).
	// Filled green if the middle button is down; otherwise tinted by scroll
	// flash decay.
	// -----------------------------------------------------------------
	const FVector2f WheelSize = NormalizedToLocal(FVector2f(WheelWidth, WheelHeight), LocalSize);
	const FVector2f WheelCenter = NormalizedToLocal(FVector2f(ButtonMidX, WheelCenterY), LocalSize);
	const FVector2f WheelTL(WheelCenter.X - WheelSize.X * 0.5f, WheelCenter.Y - WheelSize.Y * 0.5f);

	const bool bMMB = State->PressedKeys.Contains(EKeys::MiddleMouseButton);

	if (bMMB)
	{
		// Middle button held: entire wheel fills.
		FilledRoundedRect(OutDrawElements, Layer, AllottedGeometry, BrushScratch,
			WheelTL, WheelSize, WheelCornerPx, Style.PressedColor);
	}
	else
	{
		// Scroll flash — only the HALF of the wheel matching the scroll
		// direction fills.  Top half fills on scroll-up (Dir=+1), bottom half
		// on scroll-down (Dir=-1).  Then draw a chevron arrow in the same
		// half.  Fade the whole thing (fill + arrow) uniformly by age.
		const double Now = FPlatformTime::Seconds();
		const double Age = Now - State->ScrollFlashTime;

		if (State->ScrollFlashTime > 0.0
			&& Age < static_cast<double>(ScrollFlashDuration)
			&& State->ScrollDirection != 0)
		{
			const float FadeAlpha = static_cast<float>(FMath::Clamp(1.0 - Age / ScrollFlashDuration, 0.0, 1.0));
			FLinearColor Flash = Style.PressedColor;
			Flash.A *= FadeAlpha;

			const bool bUp = (State->ScrollDirection > 0);

			// Half-height fill.  We draw it as a straight rectangle so the fill
			// visually terminates at the wheel's midline.  Note: the wheel
			// outline drawn later is a line polyline (MakeLines) and does NOT
			// clip fills — the fill's square corners at the outer edges will
			// peek slightly past the rounded outline.  At overlay sizes this is
			// visually imperceptible; keep in mind if you scale the widget up.
			const float HalfH = WheelSize.Y * 0.5f;
			const FVector2f HalfTL(WheelTL.X, bUp ? WheelTL.Y : WheelTL.Y + HalfH);
			const FVector2f HalfSize(WheelSize.X, HalfH);
			FilledRect(OutDrawElements, Layer, AllottedGeometry, BrushScratch,
				HalfTL, HalfSize, Flash);

			// Chevron arrow inside the filled half.  Two lines forming a ^
			// (up) or v (down).  Sized to leave a small pad from the edges.
			const float ArrowInsetX = WheelSize.X * 0.20f;
			const float ArrowInsetY = HalfH * 0.20f;
			const float ArrowW = WheelSize.X - 2.f * ArrowInsetX;
			const float ArrowH = HalfH - 2.f * ArrowInsetY;

			const float ArrowLeftX  = HalfTL.X + ArrowInsetX;
			const float ArrowRightX = HalfTL.X + ArrowInsetX + ArrowW;
			const float ArrowMidX   = HalfTL.X + WheelSize.X * 0.5f;
			const float ArrowTopY   = HalfTL.Y + ArrowInsetY;
			const float ArrowBotY   = HalfTL.Y + ArrowInsetY + ArrowH;

			TArray<FVector2f> Chevron;
			Chevron.Reserve(3);
			if (bUp)
			{
				// ^ : bottom-left → top-center → bottom-right
				Chevron.Add(FVector2f(ArrowLeftX,  ArrowBotY));
				Chevron.Add(FVector2f(ArrowMidX,   ArrowTopY));
				Chevron.Add(FVector2f(ArrowRightX, ArrowBotY));
			}
			else
			{
				// v : top-left → bottom-center → top-right
				Chevron.Add(FVector2f(ArrowLeftX,  ArrowTopY));
				Chevron.Add(FVector2f(ArrowMidX,   ArrowBotY));
				Chevron.Add(FVector2f(ArrowRightX, ArrowTopY));
			}

			// Arrow contrasts against the green fill for readability.
			FLinearColor ArrowColor(0.05f, 0.05f, 0.05f, FadeAlpha);
			FSlateDrawElement::MakeLines(OutDrawElements, Layer + 1,
				AllottedGeometry.ToPaintGeometry(),
				MoveTemp(Chevron), ESlateDrawEffect::None, ArrowColor,
				/*bAntialias=*/ true, FMath::Max(2.f, Style.LineThickness * 1.5f));
		}
	}

	// Wheel border on top.  Line-based (no brush fill) so nothing paints
	// behind the wheel body.
	RoundedRectOutline(OutDrawElements, Layer + 2, AllottedGeometry,
		WheelTL, WheelSize, WheelCornerPx, Style.OutlineColor, Style.LineThickness);
	Layer += 3;

	// -----------------------------------------------------------------
	// Cable tail — small pill extending below the body for silhouette.
	// -----------------------------------------------------------------
	const FVector2f TailSize = NormalizedToLocal(FVector2f(TailWidth, TailEndY - TailStartY), LocalSize);
	const FVector2f TailTL(
		NormalizedToLocal(FVector2f(0.5f - TailWidth * 0.5f, TailStartY), LocalSize).X,
		NormalizedToLocal(FVector2f(0.0f, TailStartY), LocalSize).Y);
	RoundedRectOutline(OutDrawElements, Layer, AllottedGeometry,
		TailTL, TailSize, TailSize.X * 0.5f, Style.OutlineColor, Style.LineThickness);
	++Layer;

	return Layer;
}

#endif // !UE_BUILD_SHIPPING
