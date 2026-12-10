// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/SAudioToolkitRangeKnobWidget.h"

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Layout/ArrangedWidget.h"
#include "Styling/WidgetStyle.h"
#include "Utils/AudioToolkitArcFillPainter.h"
#include "Utils/AudioToolkitFillPainterUtils.h"
#include "Widgets/SAudioToolkitKnobDialWidget.h"

namespace UE::Audio::WidgetToolkit
{
	void SAudioToolkitRangeKnobWidget::Construct(const FArguments& InArgs)
	{
		SAudioToolkitKnobWidget::Construct(InArgs._KnobArgs);

		RangeIndicator = InArgs._RangeIndicator;
		RangeIndicatorFill.Color = InArgs._RangeIndicatorColor;
	}

	int32 SAudioToolkitRangeKnobWidget::OnPaint(const FPaintArgs& InArgs, const FGeometry& InAllottedGeometry, const FSlateRect& InCullingRect, FSlateWindowElementList& OutDrawElements, int32 InLayerId, const FWidgetStyle& InWidgetStyle, bool bInParentEnabled) const
	{
		const int32 LayerId = SAudioToolkitKnobWidget::OnPaint(InArgs, InAllottedGeometry, InCullingRect, OutDrawElements, InLayerId, InWidgetStyle, bInParentEnabled);

		const TOptional<FVector2f> Range = RangeIndicator.Get();
		if (!Range.IsSet() || !KnobDial.IsValid())
		{
			return LayerId;
		}

		const float RangeStart = FMath::Clamp(FMath::Min(Range->X, Range->Y), 0.0f, 1.0f);
		const float RangeEnd   = FMath::Clamp(FMath::Max(Range->X, Range->Y), 0.0f, 1.0f);
		if (RangeEnd <= RangeStart)
		{
			return LayerId;
		}

		// The dial's geometry is arranged for this paint rather than kept from the dial's last one, which goes stale while a
		// panel culls the dial. If the dial lies outside the culling rect, then the band is skipped as well, as the dial is.
		const TSharedRef<SWidget> DialWidget = KnobDial.ToSharedRef();
		TSet<TSharedRef<SWidget>> WidgetsToFind;
		WidgetsToFind.Add(DialWidget);
		TMap<TSharedRef<SWidget>, FArrangedWidget> ArrangedWidgets;
		FindChildGeometries(InAllottedGeometry, WidgetsToFind, ArrangedWidgets);
		const FArrangedWidget* ArrangedDial = ArrangedWidgets.Find(DialWidget);
		if (!ArrangedDial || !FSlateRect::DoRectanglesIntersect(ArrangedDial->Geometry.GetRenderBoundingRect(), InCullingRect))
		{
			return LayerId;
		}

		// The band follows the dial: as thick as the track, outside it and kept within the dial. The arcs feather a pixel past
		// each edge, so the band starts two feathers out, where neither edge's fade reaches the other. If the dial leaves less
		// than half the track's thickness outside it, then the band covers the track itself, since a band thinner than that
		// would read as a sliver.
		const FGeometry& DialPaintGeometry = ArrangedDial->Geometry;
		const SAudioToolkitKnobDialWidget::FDialGeometry Dial = KnobDial->ComputeDialGeometry(DialPaintGeometry.GetLocalSize());
		const float TrackThickness = Dial.TrackOuterRadius - Dial.InnerRadius;
		const float BandInnerRadius = Dial.TrackOuterRadius + 2.0f * FillPainterUtils::ComputeFeather(DialPaintGeometry);
		const float BandOuterRadius = FMath::Min(BandInnerRadius + TrackThickness, Dial.OuterRadius);
		const bool bHasRoomOutsideTrack = BandOuterRadius > BandInnerRadius && BandOuterRadius - BandInnerRadius >= 0.5f * TrackThickness;

		// The knob's own color and opacity tints the band too, as SCompoundWidget blends it into what its children paint with.
		const FWidgetStyle KnobStyle = FWidgetStyle(InWidgetStyle).BlendColorAndOpacityTint(GetColorAndOpacity());
		const FAudioToolkitArcFillPaintParams RangeParams
		{
			.Center          = FVector2D(Dial.Center),
			.InnerRadius     = bHasRoomOutsideTrack ? BandInnerRadius : Dial.InnerRadius,
			.OuterRadius     = bHasRoomOutsideTrack ? BandOuterRadius : Dial.TrackOuterRadius,
			.ArcStartAngle   = Dial.ArcStartRadians + Dial.ArcSweepRadians * RangeStart,
			.ArcSweepAngle   = Dial.ArcSweepRadians * (RangeEnd - RangeStart),
			.WidgetStyleTint = KnobStyle.GetColorAndOpacityTint(),
			.DrawEffects     = ShouldBeEnabled(bInParentEnabled) ? ESlateDrawEffect::None : ESlateDrawEffect::DisabledEffect
		};

		return ArcFillPainter::PaintArcFill(OutDrawElements, LayerId + 1, DialPaintGeometry, RangeIndicatorFill, RangeParams);
	}

	bool SAudioToolkitRangeKnobWidget::ComputeVolatility() const
	{
		// If the knob draws a band, then it repaints each frame, since the band follows the bound span and color and the
		// dial's settings, and a settings push repaints the dial rather than this widget.
		return SAudioToolkitKnobWidget::ComputeVolatility() || RangeIndicator.IsBound() || RangeIndicator.Get().IsSet() || RangeIndicatorFill.Color.IsBound();
	}
}
