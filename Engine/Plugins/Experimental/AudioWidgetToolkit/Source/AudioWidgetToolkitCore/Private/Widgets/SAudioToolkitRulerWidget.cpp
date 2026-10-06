// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/SAudioToolkitRulerWidget.h"

#include "Algo/Accumulate.h"
#include "Algo/Transform.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Internationalization/Internationalization.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/StyleDefaults.h"
#include "Utils/AudioToolkitFillPainterUtils.h"

namespace UE::Audio::WidgetToolkit
{
	void SAudioToolkitRulerWidget::Construct(const FArguments& InArgs)
	{
		Orientation = InArgs._Orientation;
		UnitsText = InArgs._UnitsText;

		SetSettings(InArgs._Settings);
	}

	void SAudioToolkitRulerWidget::SetSettings(const FAudioToolkitRulerSettings& InSettings)
	{
		Settings = InSettings;

		// ClampMin only applies in the Details panel; Blueprint and C++ writes can still be negative.
		Settings.HashLength    = FMath::Max(Settings.HashLength, 0.0f);
		Settings.HashThickness = FMath::Max(Settings.HashThickness, 0.0f);
		Settings.HashOffset    = FMath::Max(Settings.HashOffset, 0.0f);
		Settings.LabelGap      = FMath::Max(Settings.LabelGap, 0.0f);

		// The default composite font is not a property: editing Font Family clears it and undo cannot restore it, which
		// would leave the labels on the last-resort font (glyph boxes).
		if (!Settings.LabelFont.HasValidFont())
		{
			Settings.LabelFont.CompositeFont = FStyleDefaults::GetFontInfo().CompositeFont;
		}

		MarkTicksDirty(EInvalidateWidgetReason::Layout);
	}

	void SAudioToolkitRulerWidget::SetMapper(const FAudioToolkitValueMapper& InMapper)
	{
		Mapper = InMapper;

		// The range ends feed the reserved label width.
		MarkTicksDirty(EInvalidateWidgetReason::Layout);
	}

	void SAudioToolkitRulerWidget::SetTravelInsets(float InStartInsetFraction, float InEndInsetFraction)
	{
		TravelStartInsetFraction = InStartInsetFraction;
		TravelEndInsetFraction = InEndInsetFraction;

		MarkTicksDirty(EInvalidateWidgetReason::Paint);
	}

	void SAudioToolkitRulerWidget::SetOrientation(const TAttribute<TEnumAsByte<EOrientation>>& InOrientation)
	{
		Orientation = InOrientation;

		MarkTicksDirty(EInvalidateWidgetReason::Layout | EInvalidateWidgetReason::Volatility);
	}

	void SAudioToolkitRulerWidget::SetUnitsText(const TAttribute<FText>& InUnitsText)
	{
		UnitsText = InUnitsText;

		MarkTicksDirty(EInvalidateWidgetReason::Layout | EInvalidateWidgetReason::Volatility);
	}

	void SAudioToolkitRulerWidget::MarkTicksDirty(EInvalidateWidgetReason InReason)
	{
		bTicksDirty = true;

		Invalidate(InReason);
	}

	FString SAudioToolkitRulerWidget::ResolveUnitsSuffix() const
	{
		return Settings.bShowLabelUnits ? UnitsText.Get(FText::GetEmpty()).ToString() : FString();
	}

	void SAudioToolkitRulerWidget::RefreshTickCache(float InWidgetLength, EOrientation InOrientation) const
	{
		const FString UnitsSuffix = ResolveUnitsSuffix();

		// Labels format numbers for the current culture, which can change at runtime without notifying the ruler.
		const FCultureRef Culture = FInternationalization::Get().GetCurrentCulture();
		const bool bLabelInputsChanged = bTicksDirty || InOrientation != CachedOrientation || UnitsSuffix != CachedUnitsSuffix || CachedCulture != Culture;
		const bool bInputsUnchanged = !bLabelInputsChanged && InWidgetLength == CachedWidgetLength;

		if (bInputsUnchanged)
		{
			return;
		}

		bTicksDirty = false;
		CachedWidgetLength = InWidgetLength;
		CachedOrientation = InOrientation;
		CachedUnitsSuffix = UnitsSuffix;
		CachedCulture = Culture;

		const TSharedRef<FSlateFontMeasure> FontMeasure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
		const bool bVertical = InOrientation == Orient_Vertical;

		const FAudioToolkitRulerTickParams Params{
			.WidgetLength     = InWidgetLength,
			.TravelStartInset = TravelStartInsetFraction * InWidgetLength,
			.TravelEndInset   = TravelEndInsetFraction * InWidgetLength,
			.Step             = Settings.Step,
			.MinSpacing       = Settings.MinSpacing,
			.bShowLabels      = Settings.bShowLabels,
			.UnitsSuffix      = UnitsSuffix };

		CachedTicks = BuildRulerTicks(Mapper, Params, [&FontMeasure, this, bVertical](const FString& InLabel)
		{
			const FVector2D LabelSize = FontMeasure->Measure(InLabel, Settings.LabelFont);

			return static_cast<float>(bVertical ? LabelSize.Y : LabelSize.X);
		});

		CachedLabelSizes.Reset();

		if (Settings.bShowLabels)
		{
			const auto MeasureTickLabel = [&FontMeasure, this](const FAudioToolkitRulerTick& InTick) { return FontMeasure->Measure(InTick.Label, Settings.LabelFont); };

			Algo::Transform(CachedTicks, CachedLabelSizes, MeasureTickLabel);
		}

		// Only a length change keeps the previous size: the owner sizes the ruler's length from the overhang, so a size that
		// could also shrink with the length might alternate between two label sets every frame.
		const auto TakeLarger = [](const FVector2D& InA, const FVector2D& InB) { return FVector2D::Max(InA, InB); };
		const FVector2D PreviousLabelSize = bLabelInputsChanged ? FVector2D::ZeroVector : CachedTickLabelSize;
		const FVector2D TickLabelSize = Algo::Accumulate(CachedLabelSizes, PreviousLabelSize, TakeLarger);

		// The desired size and the owner's reserved overhang depend on the tick labels, which only paint rebuilds.
		if (TickLabelSize != CachedTickLabelSize)
		{
			CachedTickLabelSize = TickLabelSize;
			const_cast<SAudioToolkitRulerWidget*>(this)->Invalidate(EInvalidateWidgetReason::Layout);
		}
	}

	FVector2D SAudioToolkitRulerWidget::ComputeLargestLabelSize() const
	{
		const TSharedRef<FSlateFontMeasure> FontMeasure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();

		const auto MeasureLabel = [&FontMeasure, this](const FString& InLabel)
		{
			return FontMeasure->Measure(InLabel, Settings.LabelFont);
		};

		// Before the first paint there are no ticks; the range ends approximate the largest labels either way.
		const FAudioToolkitValueRange Range = Mapper.GetEffectiveRange();
		const FString UnitsSuffix = ResolveUnitsSuffix();
		const FVector2D StartLabel = MeasureLabel(FormatRulerLabel(Range.Start, 0, Mapper.GetMapping(), UnitsSuffix));
		const FVector2D EndLabel = MeasureLabel(FormatRulerLabel(Range.End, 0, Mapper.GetMapping(), UnitsSuffix));

		return FVector2D::Max(CachedTickLabelSize, FVector2D::Max(StartLabel, EndLabel));
	}

	float SAudioToolkitRulerWidget::GetLabelOverhang() const
	{
		if (!Settings.bShowRuler || !Settings.bShowLabels)
		{
			return 0.0f;
		}

		const FVector2D LabelSize = ComputeLargestLabelSize();

		return 0.5f * static_cast<float>(Orientation.Get() == Orient_Vertical ? LabelSize.Y : LabelSize.X);
	}

	FVector2D SAudioToolkitRulerWidget::ComputeDesiredSize(float InLayoutScaleMultiplier) const
	{
		if (!Settings.bShowRuler)
		{
			return FVector2D::ZeroVector;
		}

		const bool bVertical = Orientation.Get() == Orient_Vertical;
		const FVector2D LabelSize = Settings.bShowLabels ? ComputeLargestLabelSize() : FVector2D::ZeroVector;
		const float LabelRoom = Settings.bShowLabels ? Settings.LabelGap + static_cast<float>(bVertical ? LabelSize.X : LabelSize.Y) : 0.0f;
		const float CrossSize = Settings.HashOffset + Settings.HashLength + LabelRoom;

		return bVertical ? FVector2D(CrossSize, 0.0) : FVector2D(0.0, CrossSize);
	}

	bool SAudioToolkitRulerWidget::ComputeVolatility() const
	{
		return SLeafWidget::ComputeVolatility() || Orientation.IsBound() || UnitsText.IsBound();
	}

	int32 SAudioToolkitRulerWidget::OnPaint(const FPaintArgs& InArgs, const FGeometry& InAllottedGeometry, const FSlateRect& InCullingRect, FSlateWindowElementList& OutDrawElements, int32 InLayerId, const FWidgetStyle& InWidgetStyle, bool bInParentEnabled) const
	{
		if (!Settings.bShowRuler)
		{
			return InLayerId;
		}

		const FVector2D LocalSize = InAllottedGeometry.GetLocalSize();
		const EOrientation ResolvedOrientation = Orientation.Get();
		const bool bVertical = ResolvedOrientation == Orient_Vertical;
		const float WidgetLength = static_cast<float>(bVertical ? LocalSize.Y : LocalSize.X);
		const float CrossSize = static_cast<float>(bVertical ? LocalSize.X : LocalSize.Y);

		RefreshTickCache(WidgetLength, ResolvedOrientation);

		// Hashes sit HashOffset away from the bar-facing edge; labels sit beyond them, away from the bar.
		const bool bOnLeftOrTop = Settings.Side == EAudioToolkitRulerSide::LeftOrTop;
		const float HashCrossStart = bOnLeftOrTop ? CrossSize - Settings.HashOffset - Settings.HashLength : Settings.HashOffset;

		// Slate snaps each box edge to whole pixels on its own, so a thickness that is not a whole number of physical pixels
		// (DPI scaling, zoom) would round to different heights per hash.
		const float PixelScale = FMath::Max(InAllottedGeometry.Scale, UE_KINDA_SMALL_NUMBER);
		const float HashThickness = Settings.HashThickness > 0.0f ? FMath::Max(FMath::RoundToFloat(Settings.HashThickness * PixelScale), 1.0f) / PixelScale : 0.0f;
		const FVector2D HashSize = bVertical ? FVector2D(Settings.HashLength, HashThickness) : FVector2D(HashThickness, Settings.HashLength);

		const ESlateDrawEffect DrawEffect = ShouldBeEnabled(bInParentEnabled) ? ESlateDrawEffect::None : ESlateDrawEffect::DisabledEffect;
		const FLinearColor HashColor = Settings.HashColor * InWidgetStyle.GetColorAndOpacityTint();
		const FLinearColor LabelColor = Settings.LabelColor * InWidgetStyle.GetColorAndOpacityTint();

		for (int32 TickIndex = 0; TickIndex < CachedTicks.Num(); ++TickIndex)
		{
			const FAudioToolkitRulerTick& Tick = CachedTicks[TickIndex];

			// Travel coordinates run from the bottom when vertical, so they flip against local Y.
			const float HashAlong = bVertical ? WidgetLength - Tick.HashTravelPosition : Tick.HashTravelPosition;
			const float HashAlongStart = HashAlong - 0.5f * HashThickness;
			const FVector2D HashTopLeft = bVertical ? FVector2D(HashCrossStart, HashAlongStart) : FVector2D(HashAlongStart, HashCrossStart);

			FSlateDrawElement::MakeBox(
				OutDrawElements,
				InLayerId,
				InAllottedGeometry.ToPaintGeometry(HashSize, FSlateLayoutTransform(HashTopLeft)),
				FillPainterUtils::GetWhiteBrush(),
				DrawEffect,
				HashColor);

			if (Settings.bShowLabels)
			{
				const FVector2D& LabelSize = CachedLabelSizes[TickIndex];
				const float LabelCrossSize = static_cast<float>(bVertical ? LabelSize.X : LabelSize.Y);
				const float LabelAlongStart = bVertical ? WidgetLength - Tick.LabelTravelStart - Tick.LabelTravelExtent : Tick.LabelTravelStart;
				const float LabelCrossStart = bOnLeftOrTop ? HashCrossStart - Settings.LabelGap - LabelCrossSize : HashCrossStart + Settings.HashLength + Settings.LabelGap;
				const FVector2D LabelTopLeft = bVertical ? FVector2D(LabelCrossStart, LabelAlongStart) : FVector2D(LabelAlongStart, LabelCrossStart);

				FSlateDrawElement::MakeText(
					OutDrawElements,
					InLayerId,
					InAllottedGeometry.ToPaintGeometry(LabelSize, FSlateLayoutTransform(LabelTopLeft)),
					Tick.Label,
					Settings.LabelFont,
					DrawEffect,
					LabelColor);
			}
		}

		return InLayerId;
	}
}
