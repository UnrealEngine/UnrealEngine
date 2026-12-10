// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/SAudioToolkitMeterBarWidget.h"

#include "Misc/Optional.h"
#include "Rendering/DrawElements.h"
#include "Utils/AudioToolkitFillPainterUtils.h"
#include "Widgets/SAudioToolkitFillWidget.h"
#include "Widgets/SOverlay.h"

namespace UE::Audio::WidgetToolkit
{
	namespace SAudioToolkitMeterBarWidgetPrivate
	{
		// A line across the bar, in the bar's local space.
		struct FLevelLineBox
		{
			FVector2f TopLeft = FVector2f::ZeroVector;
			FVector2f Size = FVector2f::ZeroVector;
		};

		// How far a rounded end narrows the bar on each side, InDistanceFromEnd along the travel from that end.
		float ComputeCornerInset(float InCornerRadius, float InDistanceFromEnd)
		{
			if (InDistanceFromEnd >= InCornerRadius)
			{
				return 0.0f;
			}

			const float DistanceFromArcCenter = InCornerRadius - FMath::Max(InDistanceFromEnd, 0.0f);

			return InCornerRadius - FMath::Sqrt(FMath::Max(InCornerRadius * InCornerRadius - DistanceFromArcCenter * DistanceFromArcCenter, 0.0f));
		}

		// The box of a line across the bar at InNormalizedPosition; unset when there is nothing to draw.
		TOptional<FLevelLineBox> ComputeLevelLineBox(const FVector2f& InLocalSize, EOrientation InOrientation, float InCornerRadius, float InNormalizedPosition, float InThickness)
		{
			if (InThickness <= 0.0f)
			{
				return TOptional<FLevelLineBox>();
			}

			const bool bVertical = InOrientation == Orient_Vertical;
			const float TravelLength = static_cast<float>(bVertical ? InLocalSize.Y : InLocalSize.X);
			const float CrossSize = static_cast<float>(bVertical ? InLocalSize.X : InLocalSize.Y);
			const float Thickness = FMath::Min(InThickness, TravelLength);

			// Measured from travel start (bottom / left) like the fill, and clamped so the whole line stays inside the bar.
			const float LineStart = FMath::Clamp(FMath::Clamp(InNormalizedPosition, 0.0f, 1.0f) * TravelLength - 0.5f * Thickness, 0.0f, TravelLength - Thickness);

			// Within a rounded end, the line shortens to the silhouette at its edge nearest that end, so it fits entirely
			// inside. The radius is limited the same way the fill painter limits it.
			const float EffectiveCornerRadius = FMath::Min3(InCornerRadius, 0.5f * CrossSize, 0.5f * TravelLength);
			const float NearestEndDistance = FMath::Min(LineStart, TravelLength - LineStart - Thickness);
			const float CrossInset = ComputeCornerInset(EffectiveCornerRadius, NearestEndDistance);
			const float LineCrossSize = CrossSize - 2.0f * CrossInset;

			if (LineCrossSize <= 0.0f)
			{
				return TOptional<FLevelLineBox>();
			}

			return FLevelLineBox{
				.TopLeft = bVertical ? FVector2f(CrossInset, TravelLength - LineStart - Thickness) : FVector2f(LineStart, CrossInset),
				.Size    = bVertical ? FVector2f(LineCrossSize, Thickness) : FVector2f(Thickness, LineCrossSize) };
		}
	}

	void SAudioToolkitMeterBarWidget::Construct(const FArguments& InArgs)
	{
		Orientation = InArgs._Orientation;

		ChildSlot
		[
			SNew(SOverlay)

			// Background layer
			+ SOverlay::Slot()
			[
				SAssignNew(BackgroundFill, SAudioToolkitFillWidget)
				.Color(InArgs._BackgroundColor)
				.FillOrientation(InArgs._Orientation)
				.ShowFill(InArgs._ShowBackground)
			]

			// Value bar layer
			+ SOverlay::Slot()
			[
				SAssignNew(BarFill, SAudioToolkitFillWidget)
				.Color(InArgs._FillColor)
				.FillAmount(InArgs._Value)
				.FillMode(MeterWidgetSettingsDefaults::FillMode)
				.FillOrientation(InArgs._Orientation)
			]
		];

		// Bound attributes assigned above survive the SetSettings push; constants belong in the Settings argument.
		SetSettings(InArgs._Settings);
	}

	void SAudioToolkitMeterBarWidget::SetSettings(const FAudioToolkitMeterWidgetSettings& InSettings)
	{
		BackgroundFill->SetFillPainterSettings(InSettings.BarBackground);
		BarFill->SetFillPainterSettings(InSettings.Bar);

		BackgroundFill->SetFillOrientation(InSettings.Orientation);
		BarFill->SetFillOrientation(InSettings.Orientation);

		BackgroundFill->SetCornerRadius(InSettings.CornerRadius);
		BarFill->SetCornerRadius(InSettings.CornerRadius);
		CornerRadius = FMath::Max(InSettings.CornerRadius, 0.0f);

		if (!Orientation.IsBound())
		{
			Orientation = InSettings.Orientation;
		}

		bShowPeak     = InSettings.bShowPeak;
		PeakColor     = InSettings.PeakColor;
		PeakThickness = InSettings.PeakThickness;

		bShowClipping     = InSettings.bShowClipping;
		ClippingColor     = InSettings.ClippingColor;
		ClippingThickness = InSettings.ClippingThickness;

		DesiredSize = InSettings.DesiredSize;

		Invalidate(EInvalidateWidgetReason::Layout);
	}

	void SAudioToolkitMeterBarWidget::SetValue(float InValue)
	{
		BarFill->SetFillAmount(InValue);
	}

	void SAudioToolkitMeterBarWidget::SetValueStart(float InNormalizedStart)
	{
		BarFill->SetFillStart(InNormalizedStart);
	}

	void SAudioToolkitMeterBarWidget::SetPeakValue(float InNormalizedPeak)
	{
		if (PeakValue == InNormalizedPeak)
		{
			return;
		}

		PeakValue = InNormalizedPeak;

		if (bShowPeak)
		{
			Invalidate(EInvalidateWidgetReason::Paint);
		}
	}

	void SAudioToolkitMeterBarWidget::SetClippingValue(float InNormalizedClipping)
	{
		if (ClippingValue == InNormalizedClipping)
		{
			return;
		}

		ClippingValue = InNormalizedClipping;

		if (bShowClipping)
		{
			Invalidate(EInvalidateWidgetReason::Paint);
		}
	}

	void SAudioToolkitMeterBarWidget::SetAnimatedFill(bool bInAnimatedFill)
	{
		BackgroundFill->SetAnimatedFill(bInAnimatedFill);
		BarFill->SetAnimatedFill(bInAnimatedFill);
	}

	void SAudioToolkitMeterBarWidget::SetProceduralFill(const TSharedPtr<IAudioToolkitProceduralFill>& InProceduralFill)
	{
		BarFill->SetProceduralFill(InProceduralFill);
	}

	FVector2D SAudioToolkitMeterBarWidget::ComputeDesiredSize(float InLayoutScaleMultiplier) const
	{
		return DesiredSize;
	}

	bool SAudioToolkitMeterBarWidget::ComputeVolatility() const
	{
		return SCompoundWidget::ComputeVolatility() || Orientation.IsBound();
	}

	int32 SAudioToolkitMeterBarWidget::OnPaint(const FPaintArgs& InArgs, const FGeometry& InAllottedGeometry, const FSlateRect& InCullingRect, FSlateWindowElementList& OutDrawElements, int32 InLayerId, const FWidgetStyle& InWidgetStyle, bool bInParentEnabled) const
	{
		using namespace SAudioToolkitMeterBarWidgetPrivate;

		int32 LayerId = SCompoundWidget::OnPaint(InArgs, InAllottedGeometry, InCullingRect, OutDrawElements, InLayerId, InWidgetStyle, bInParentEnabled);

		const FVector2f LocalSize = InAllottedGeometry.GetLocalSize();
		const EOrientation BarOrientation = Orientation.Get();
		const ESlateDrawEffect DrawEffect = ShouldBeEnabled(bInParentEnabled) ? ESlateDrawEffect::None : ESlateDrawEffect::DisabledEffect;

		// Each line gets its own layer above the fills, so the clipping line always paints over the peak line.
		const auto DrawLevelLine = [&](float InNormalizedPosition, float InThickness, const FLinearColor& InColor)
		{
			const TOptional<FLevelLineBox> LineBox = ComputeLevelLineBox(LocalSize, BarOrientation, CornerRadius, InNormalizedPosition, InThickness);

			if (LineBox.IsSet())
			{
				++LayerId;

				FSlateDrawElement::MakeBox(
					OutDrawElements,
					LayerId,
					InAllottedGeometry.ToPaintGeometry(LineBox->Size, FSlateLayoutTransform(LineBox->TopLeft)),
					FillPainterUtils::GetWhiteBrush(),
					DrawEffect,
					InColor * InWidgetStyle.GetColorAndOpacityTint());
			}
		};

		if (bShowPeak)
		{
			DrawLevelLine(PeakValue, PeakThickness, PeakColor);
		}

		if (bShowClipping)
		{
			DrawLevelLine(ClippingValue, ClippingThickness, ClippingColor);
		}

		return LayerId;
	}
}
