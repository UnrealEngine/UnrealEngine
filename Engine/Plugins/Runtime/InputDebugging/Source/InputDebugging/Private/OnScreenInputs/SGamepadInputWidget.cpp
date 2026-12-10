// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SGamepadInputWidget.h"

#if !UE_BUILD_SHIPPING

#include "GamepadLayout.h"
#include "HAL/PlatformTime.h"
#include "InputCoreTypes.h"
#include "OnScreenInputState.h"
#include "OnScreenInputsStyle.h"
#include "Rendering/DrawElements.h"

using namespace OnScreenInputs::GamepadLayout;

// -----------------------------------------------------------------------------
// Constants / helpers local to this widget
// -----------------------------------------------------------------------------

namespace SGamepadInputWidgetPrivate
{
	/**
	 * UE gamepad axes report +1 = UP for Y. Slate widget space has +1 = DOWN.
	 * Any stick-derived position placed in the widget must be flipped on Y.
	 */
	FORCEINLINE FVector2f FlipStickY(const FVector2D& StickValue)
	{
		return FVector2f(static_cast<float>(StickValue.X), static_cast<float>(-StickValue.Y));
	}

	/** Convert widget local size to FVector2f once per group-draw. */
	FORCEINLINE FVector2f LocalSizeOf(const FGeometry& Geo)
	{
		const FVector2f S = Geo.GetLocalSize();
		return FVector2f(static_cast<float>(S.X), static_cast<float>(S.Y));
	}
}

using namespace SGamepadInputWidgetPrivate;

// -----------------------------------------------------------------------------
// Construct / size
// -----------------------------------------------------------------------------

void SGamepadInputWidget::Construct(const FArguments& InArgs)
{
	State = InArgs._State;
	check(State);
}

FVector2D SGamepadInputWidget::ComputeDesiredSize(float) const
{
	const FOnScreenInputsStyle& Style = FOnScreenInputsStyle::Get();
	return FVector2D(Style.OverlayWidth, Style.OverlayHeight);
}

// -----------------------------------------------------------------------------
// OnPaint
// -----------------------------------------------------------------------------

int32 SGamepadInputWidget::OnPaint(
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

	// Fresh pool for this paint (keeps reserved capacity so brush pointers
	// stay valid until the draw list is submitted).
	BrushScratch.Reset();

	int32 Layer = LayerId;
	Layer = DrawBodyOutline    (OutDrawElements, AllottedGeometry, Layer);
	Layer = DrawTouchpad       (OutDrawElements, AllottedGeometry, Layer);
	Layer = DrawSpecialButtons (OutDrawElements, AllottedGeometry, Layer);
	Layer = DrawDPad           (OutDrawElements, AllottedGeometry, Layer);
	Layer = DrawFaceButtons    (OutDrawElements, AllottedGeometry, Layer);
	Layer = DrawBumpers        (OutDrawElements, AllottedGeometry, Layer);
	Layer = DrawTriggers       (OutDrawElements, AllottedGeometry, Layer);
	Layer = DrawSticks         (OutDrawElements, AllottedGeometry, Layer);

	return Layer;
}

// =============================================================================
//  Element groups
// =============================================================================

int32 SGamepadInputWidget::DrawBodyOutline(
	FSlateWindowElementList& OutDrawElements,
	const FGeometry& Geo,
	const int32 LayerId) const
{
	using namespace OnScreenInputsDraw;

	const FVector2f LocalSize = LocalSizeOf(Geo);
	const FLinearColor Color  = FOnScreenInputsStyle::Get().OutlineColor;
	const float Thickness     = FOnScreenInputsStyle::Get().LineThickness;

	// Build the full closed loop from the right half:
	//   right[0..N-1] + reversed(right[1..N-2] mirrored across x=0.5) + right[0]
	//
	// Skipping the first & last mirrored points avoids duplicate axis points
	// that would produce zero-length segments and anti-alias artifacts.
	TArray<FVector2f> Points;
	Points.Reserve(BodyOutlineRightHalfNum * 2);

	for (int32 i = 0; i < BodyOutlineRightHalfNum; ++i)
	{
		const FLayoutPoint& P = BodyOutlineRightHalf[i];
		Points.Add(NormalizedToLocal(FVector2f(P.X, P.Y), LocalSize));
	}
	for (int32 i = BodyOutlineRightHalfNum - 2; i >= 1; --i)
	{
		const FLayoutPoint& P = BodyOutlineRightHalf[i];
		Points.Add(NormalizedToLocal(FVector2f(1.f - P.X, P.Y), LocalSize));
	}
	// Close the loop.  Copy into a local first — TArray::Add asserts if the
	// argument's address lies within the array's own storage.
	const FVector2f LoopClose = Points[0];
	Points.Add(LoopClose);

	FSlateDrawElement::MakeLines(
		OutDrawElements, LayerId, Geo.ToPaintGeometry(),
		MoveTemp(Points), ESlateDrawEffect::None, Color, /*bAntialias=*/ true, Thickness);

	return LayerId + 1;
}

int32 SGamepadInputWidget::DrawTouchpad(
	FSlateWindowElementList& OutDrawElements,
	const FGeometry& Geo,
	const int32 LayerId) const
{
	using namespace OnScreenInputsDraw;

	// Touchpad renders only on PlayStation-family pads.  Other pads simply
	// leave the space empty rather than reshuffling the layout.
	if (State->PadType != EDetectedPadType::PlayStation)
	{
		return LayerId;
	}

	const FOnScreenInputsStyle& Style = FOnScreenInputsStyle::Get();
	const FVector2f LocalSize = LocalSizeOf(Geo);

	const FVector2f Size   = NormalizedToLocal(FVector2f(TouchpadSize.X, TouchpadSize.Y), LocalSize);
	const FVector2f Center = NormalizedToLocal(FVector2f(TouchpadCenter.X, TouchpadCenter.Y), LocalSize);
	const FVector2f TopLeft(Center.X - Size.X * 0.5f, Center.Y - Size.Y * 0.5f);
	const float PixelCornerRadius = TouchpadCornerRadius * LocalSize.Y;

	const bool bPressed = State->PressedKeys.Contains(EKeys::Gamepad_Special_Left);
	const bool bTouched = State->PressedKeys.Contains(EKeys::Gamepad_Special_Left_Touched);

	int32 Layer = LayerId;

	if (bPressed)
	{
		FilledRoundedRect(OutDrawElements, Layer, Geo, BrushScratch, TopLeft, Size, PixelCornerRadius, Style.AnalogFillColor);
	}

	// The visible boundary uses a straight-rect outline (sharp corners); the
	// corner radius only shapes the pressed fill.  Reads fine at this size.
	RectOutline(
		OutDrawElements, Layer, Geo, TopLeft, Size,
		bPressed ? Style.PressedColor : Style.OutlineColor, Style.LineThickness);
	++Layer;

	if (bTouched)
	{
		const float DotRadius = TouchpadTouchDotRadius * LocalSize.Y;
		if (Size.X <= UE_SMALL_NUMBER || Size.Y <= UE_SMALL_NUMBER)
		{
			return Layer;
		}

		const float TouchpadHalfWidth = Size.X * 0.5f;
		const float TouchpadHalfHeight = Size.Y * 0.5f;
		const float NormalizedInsetX = DotRadius / TouchpadHalfWidth;
		const float NormalizedInsetY = DotRadius / TouchpadHalfHeight;
		const float TouchX = FMath::Clamp(static_cast<float>(State->TouchpadPos.X), -1.f + NormalizedInsetX, 1.f - NormalizedInsetX);
		const float TouchY = FMath::Clamp(static_cast<float>(-State->TouchpadPos.Y), -1.f + NormalizedInsetY, 1.f - NormalizedInsetY);
		const FVector2f DotCenter(
			Center.X + TouchX * (Size.X * 0.5f),
			Center.Y + TouchY * (Size.Y * 0.5f));

		FilledCircle(OutDrawElements, Layer, Geo, BrushScratch, DotCenter, DotRadius, Style.PressedColor);
		++Layer;
	}

	return Layer;
}

int32 SGamepadInputWidget::DrawSpecialButtons(
	FSlateWindowElementList& OutDrawElements,
	const FGeometry& Geo,
	const int32 LayerId) const
{
	using namespace OnScreenInputsDraw;

	const FOnScreenInputsStyle& Style = FOnScreenInputsStyle::Get();
	const FVector2f LocalSize = LocalSizeOf(Geo);

	auto DrawSpecial = [&](const FLayoutPoint& NormCenter, const bool bPressed)
	{
		const FVector2f Center = NormalizedToLocal(FVector2f(NormCenter.X, NormCenter.Y), LocalSize);
		const float Radius = SpecialButtonRadius * LocalSize.Y;

		if (bPressed)
		{
			FilledCircle(OutDrawElements, LayerId, Geo, BrushScratch, Center, Radius, Style.PressedColor);
		}
		CircleOutline(
			OutDrawElements, LayerId, Geo, Center, Radius,
			bPressed ? Style.PressedColor : Style.OutlineColor, Style.LineThickness);
	};

	DrawSpecial(SpecialLeftCenter,  State->PressedKeys.Contains(EKeys::Gamepad_Special_Left));
	DrawSpecial(SpecialRightCenter, State->PressedKeys.Contains(EKeys::Gamepad_Special_Right));

	return LayerId + 1;
}

int32 SGamepadInputWidget::DrawDPad(
	FSlateWindowElementList& OutDrawElements,
	const FGeometry& Geo,
	const int32 LayerId) const
{
	using namespace OnScreenInputsDraw;

	const FOnScreenInputsStyle& Style = FOnScreenInputsStyle::Get();
	const FVector2f LocalSize = LocalSizeOf(Geo);
	const FVector2f Center = NormalizedToLocal(FVector2f(DPadCenter.X, DPadCenter.Y), LocalSize);

	const float ArmThickness = DPadArmSize.X * LocalSize.X;
	const float ArmLength    = DPadArmSize.Y * LocalSize.Y;
	const float ArmOffset    = DPadArmOffset * LocalSize.Y;

	auto DrawArm = [&](const FVector2f& ArmCenter, const FVector2f& ArmSize, const bool bPressed)
	{
		const FVector2f TopLeft(ArmCenter.X - ArmSize.X * 0.5f, ArmCenter.Y - ArmSize.Y * 0.5f);
		if (bPressed)
		{
			FilledRect(OutDrawElements, LayerId, Geo, BrushScratch, TopLeft, ArmSize, Style.PressedColor);
		}
		RectOutline(
			OutDrawElements, LayerId, Geo, TopLeft, ArmSize,
			bPressed ? Style.PressedColor : Style.OutlineColor, Style.LineThickness);
	};

	DrawArm(FVector2f(Center.X, Center.Y - ArmOffset), FVector2f(ArmThickness, ArmLength),
		State->PressedKeys.Contains(EKeys::Gamepad_DPad_Up));
	DrawArm(FVector2f(Center.X, Center.Y + ArmOffset), FVector2f(ArmThickness, ArmLength),
		State->PressedKeys.Contains(EKeys::Gamepad_DPad_Down));
	DrawArm(FVector2f(Center.X - ArmOffset, Center.Y), FVector2f(ArmLength, ArmThickness),
		State->PressedKeys.Contains(EKeys::Gamepad_DPad_Left));
	DrawArm(FVector2f(Center.X + ArmOffset, Center.Y), FVector2f(ArmLength, ArmThickness),
		State->PressedKeys.Contains(EKeys::Gamepad_DPad_Right));

	return LayerId + 1;
}

int32 SGamepadInputWidget::DrawFaceButtons(
	FSlateWindowElementList& OutDrawElements,
	const FGeometry& Geo,
	const int32 LayerId) const
{
	using namespace OnScreenInputsDraw;

	const FOnScreenInputsStyle& Style = FOnScreenInputsStyle::Get();
	const FVector2f LocalSize = LocalSizeOf(Geo);
	const FVector2f DiamondCenter = NormalizedToLocal(FVector2f(FaceButtonsCenter.X, FaceButtonsCenter.Y), LocalSize);
	const float     Radius        = FaceButtonRadius * LocalSize.Y;
	const float     Spread        = FaceButtonSpread * LocalSize.Y;

	auto DrawFace = [&](const FVector2f& ButtonCenter, const bool bPressed)
	{
		if (bPressed)
		{
			FilledCircle(OutDrawElements, LayerId, Geo, BrushScratch, ButtonCenter, Radius, Style.PressedColor);
		}
		CircleOutline(
			OutDrawElements, LayerId, Geo, ButtonCenter, Radius,
			bPressed ? Style.PressedColor : Style.OutlineColor, Style.LineThickness);
	};

	DrawFace(FVector2f(DiamondCenter.X, DiamondCenter.Y - Spread), State->PressedKeys.Contains(EKeys::Gamepad_FaceButton_Top));
	DrawFace(FVector2f(DiamondCenter.X + Spread, DiamondCenter.Y), State->PressedKeys.Contains(EKeys::Gamepad_FaceButton_Right));
	DrawFace(FVector2f(DiamondCenter.X, DiamondCenter.Y + Spread), State->PressedKeys.Contains(EKeys::Gamepad_FaceButton_Bottom));
	DrawFace(FVector2f(DiamondCenter.X - Spread, DiamondCenter.Y), State->PressedKeys.Contains(EKeys::Gamepad_FaceButton_Left));

	return LayerId + 1;
}

int32 SGamepadInputWidget::DrawBumpers(
	FSlateWindowElementList& OutDrawElements,
	const FGeometry& Geo,
	const int32 LayerId) const
{
	using namespace OnScreenInputsDraw;

	const FOnScreenInputsStyle& Style = FOnScreenInputsStyle::Get();
	const FVector2f LocalSize = LocalSizeOf(Geo);
	const FVector2f Size = NormalizedToLocal(FVector2f(BumperSize.X, BumperSize.Y), LocalSize);
	const float PixelCornerRadius = BumperCornerRadius * LocalSize.Y;

	auto DrawBumper = [&](const FLayoutPoint& NormCenter, const bool bPressed)
	{
		const FVector2f Center = NormalizedToLocal(FVector2f(NormCenter.X, NormCenter.Y), LocalSize);
		const FVector2f TopLeft(Center.X - Size.X * 0.5f, Center.Y - Size.Y * 0.5f);

		if (bPressed)
		{
			FilledRoundedRect(OutDrawElements, LayerId, Geo, BrushScratch, TopLeft, Size, PixelCornerRadius, Style.PressedColor);
		}
		// Straight-rect outline (corner radius only shapes the pressed fill).
		RectOutline(
			OutDrawElements, LayerId, Geo, TopLeft, Size,
			bPressed ? Style.PressedColor : Style.OutlineColor, Style.LineThickness);
	};

	DrawBumper(LeftBumperCenter,  State->PressedKeys.Contains(EKeys::Gamepad_LeftShoulder));
	DrawBumper(RightBumperCenter, State->PressedKeys.Contains(EKeys::Gamepad_RightShoulder));

	return LayerId + 1;
}

int32 SGamepadInputWidget::DrawTriggers(
	FSlateWindowElementList& OutDrawElements,
	const FGeometry& Geo,
	const int32 LayerId) const
{
	using namespace OnScreenInputsDraw;

	const FOnScreenInputsStyle& Style = FOnScreenInputsStyle::Get();
	const FVector2f LocalSize = LocalSizeOf(Geo);
	const FVector2f Size = NormalizedToLocal(FVector2f(TriggerSize.X, TriggerSize.Y), LocalSize);
	const float PixelCornerRadius = TriggerCornerRadius * LocalSize.X;

	auto DrawTrigger = [&](const FLayoutPoint& NormCenter, const float AnalogValue)
	{
		const FVector2f Center = NormalizedToLocal(FVector2f(NormCenter.X, NormCenter.Y), LocalSize);
		const FVector2f TopLeft(Center.X - Size.X * 0.5f, Center.Y - Size.Y * 0.5f);

		// Analog fill from BOTTOM up.
		const float ClampedValue = FMath::Clamp(AnalogValue, 0.f, 1.f);
		if (ClampedValue > UE_KINDA_SMALL_NUMBER)
		{
			const float FillHeight = Size.Y * ClampedValue;
			const FVector2f FillTopLeft(TopLeft.X, TopLeft.Y + Size.Y - FillHeight);
			const FVector2f FillSize(Size.X, FillHeight);
			FilledRoundedRect(OutDrawElements, LayerId, Geo, BrushScratch, FillTopLeft, FillSize, PixelCornerRadius, Style.AnalogFillColor);
		}

		const bool bFullyEngaged = ClampedValue >= TriggerFullyPressedThreshold;
		RectOutline(
			OutDrawElements, LayerId, Geo, TopLeft, Size,
			bFullyEngaged ? Style.PressedColor : Style.OutlineColor, Style.LineThickness);
	};

	DrawTrigger(LeftTriggerCenter,  State->LeftTrigger);
	DrawTrigger(RightTriggerCenter, State->RightTrigger);

	return LayerId + 1;
}

int32 SGamepadInputWidget::DrawSticks(
	FSlateWindowElementList& OutDrawElements,
	const FGeometry& Geo,
	const int32 LayerId) const
{
	using namespace OnScreenInputsDraw;

	const FOnScreenInputsStyle& Style = FOnScreenInputsStyle::Get();
	const FVector2f LocalSize = LocalSizeOf(Geo);
	const float OuterR   = StickOuterRadius * LocalSize.Y;
	const float InnerR   = StickInnerRadius * LocalSize.Y;
	const float DeflectR = StickDeflectionRadius * LocalSize.Y;

	int32 Layer = LayerId;

	auto DrawOneStick = [&](
		const FLayoutPoint&   NormCenter,
		const FVector2D&      StickValue,
		const TArray<FStickTrailPoint>& Trail,
		const bool                  bClicked)
	{
		const FVector2f Center = NormalizedToLocal(FVector2f(NormCenter.X, NormCenter.Y), LocalSize);

		// Outer ring.
		CircleOutline(
			OutDrawElements, Layer, Geo, Center, OuterR,
			bClicked ? Style.PressedColor : Style.OutlineColor,
			bClicked ? Style.LineThickness * 1.5f : Style.LineThickness);

		// Trail — connected polyline of recent (age-pruned) sample positions.
		if (Trail.Num() >= 2)
		{
			const double Now    = FPlatformTime::Seconds();
			const double MaxAge = static_cast<double>(Style.TrailDuration); // clamped > 0 at load

			TArray<FVector2f>    Points;
			TArray<FLinearColor> Colors;
			Points.Reserve(Trail.Num());
			Colors.Reserve(Trail.Num());

			for (const FStickTrailPoint& Pt : Trail)
			{
				const FVector2f StickPixel = FlipStickY(Pt.Value) * DeflectR;
				Points.Add(FVector2f(Center.X + StickPixel.X, Center.Y + StickPixel.Y));

				const double Age = Now - Pt.TimeSeconds;
				const float NormalizedAge = static_cast<float>(FMath::Clamp(Age / MaxAge, 0.0, 1.0));
				FLinearColor Faded = Style.TrailColor;
				Faded.A *= (1.f - NormalizedAge);
				Colors.Add(Faded);
			}

			FSlateDrawElement::MakeLines(
				OutDrawElements, Layer + 1, Geo.ToPaintGeometry(),
				MoveTemp(Points), MoveTemp(Colors),
				ESlateDrawEffect::None, FLinearColor::White, /*bAntialias=*/ true, Style.LineThickness);
		}

		// Inner dot — position from live analog value, color reflects click.
		const FVector2f LivePixel = FlipStickY(StickValue) * DeflectR;
		const FVector2f DotCenter(Center.X + LivePixel.X, Center.Y + LivePixel.Y);
		const FLinearColor DotColor = bClicked ? Style.PressedColor : Style.OutlineColor;
		FilledCircle(OutDrawElements, Layer + 2, Geo, BrushScratch, DotCenter, InnerR, DotColor);
	};

	DrawOneStick(LeftStickCenter,  State->LeftStick,  State->LeftStickTrail,
		State->PressedKeys.Contains(EKeys::Gamepad_LeftThumbstick));
	DrawOneStick(RightStickCenter, State->RightStick, State->RightStickTrail,
		State->PressedKeys.Contains(EKeys::Gamepad_RightThumbstick));

	return Layer + 3;
}

#endif // !UE_BUILD_SHIPPING
