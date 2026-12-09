// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SDataflowCacheTrackStrip.h"

#include "DataflowSimulationBinding.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/DrawElements.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"

#define LOCTEXT_NAMESPACE "SDataflowCacheTrackStrip"

void SDataflowCacheTrackStrip::Construct(const FArguments& InArgs, const TWeakPtr<FDataflowSimulationBinding>& InBinding)
{
	Binding = InBinding;
	ViewRange = InArgs._ViewRange;
}

FVector2D SDataflowCacheTrackStrip::ComputeDesiredSize(float) const
{
	// Height matches a normal list-view row; the width stretches to fill its parent slot.
	return FVector2D(0.0, 20.0);
}

int32 SDataflowCacheTrackStrip::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	const TSharedPtr<FDataflowSimulationBinding> Pinned = Binding.Pin();
	if (!Pinned.IsValid())
	{
		return LayerId;
	}

	const float LocalWidth = static_cast<float>(AllottedGeometry.Size.X);
	const float LocalHeight = static_cast<float>(AllottedGeometry.Size.Y);
	constexpr float VerticalMargin = 3.f;
	const float BarHeight = FMath::Max(2.f, LocalHeight - (2.f * VerticalMargin));

	// Always paint a subtle background so the row is visible even before anything is recorded
	// this is what tells the user the track exists at all. Colored by enable state so live vs cached is scannable.
	const bool bEnabled = Pinned->IsCacheEnabled();
	const FLinearColor BgColor = bEnabled
		? FLinearColor(0.10f, 0.10f, 0.12f, 0.55f)
		: FLinearColor(0.35f, 0.20f, 0.10f, 0.45f);

	FSlateDrawElement::MakeBox(
		OutDrawElements,
		LayerId + 1,
		AllottedGeometry.ToPaintGeometry(FVector2f(LocalWidth, BarHeight), FSlateLayoutTransform(FVector2f(0.f, VerticalMargin))),
		FAppStyle::GetBrush("WhiteBrush"),
		ESlateDrawEffect::None,
		BgColor
	);

	const float CacheDuration = Pinned->GetCachedDuration();
	if (CacheDuration <= 0.f)
	{
		// Nothing recorded yet — draw a small hint so the empty row still communicates state.
		const FSlateFontInfo HintFont = FCoreStyle::GetDefaultFontStyle("Italic", 8);
		const FString HintString = LOCTEXT("NoCacheRecordedHint", "No cache recorded").ToString();
		const TSharedRef<FSlateFontMeasure> FontMeasure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
		const FVector2f TextSize = FontMeasure->Measure(HintString, HintFont);
		const FVector2f TextOffset(6.f, (LocalHeight - static_cast<float>(TextSize.Y)) * 0.5f);

		FSlateDrawElement::MakeText(
			OutDrawElements,
			LayerId + 2,
			AllottedGeometry.ToPaintGeometry(TextSize, FSlateLayoutTransform(TextOffset)),
			HintString,
			HintFont,
			ESlateDrawEffect::None,
			FLinearColor(1.f, 1.f, 1.f, 0.4f)
		);
		return LayerId + 2;
	}

	// Enabled = green ("cached, driving playback"); disabled = grey ("cached but bypassed, live sim active").
	const FLinearColor BarColor = bEnabled
		? FLinearColor(0.15f, 0.6f, 0.2f, 0.75f)
		: FLinearColor(0.5f, 0.5f, 0.5f, 0.4f);

	const FAnimatedRange Range = ViewRange.Get();
	const double ViewMin = Range.GetLowerBoundValue();
	const double ViewMax = Range.GetUpperBoundValue();
	const double ViewSize = ViewMax - ViewMin;

	float StartPx = 0.f;
	float BarWidth = LocalWidth;
	if (ViewSize > 0.0)
	{
		// Timeline has a real time range — position the bar within it and clip to the visible portion.
		// AChaosCacheManager records frames at TimeSinceTrigger (a 0-based accumulator), so the cache's own MinTime is always 0 for regular recordings and doesn't reflect TimeRange[0].
		// Use the timeline offset (which playback also applies via ScrollBarTime = SimulationTime - TimeRange[0]) so the bar lines up with where scrubbing will replay it.
		const float CacheStart = Pinned->GetCacheDisplayStartTime();
		const float CacheEnd = CacheStart + CacheDuration;
		const double PixelsPerSecond = LocalWidth / ViewSize;
		const double VisibleStart = FMath::Max<double>(CacheStart, ViewMin);
		const double VisibleEnd = FMath::Min<double>(CacheEnd, ViewMax);
		if (VisibleEnd <= VisibleStart)
		{
			return LayerId + 1;
		}
		StartPx = static_cast<float>((VisibleStart - ViewMin) * PixelsPerSecond);
		BarWidth = FMath::Max(1.f, static_cast<float>((VisibleEnd - ViewMin) * PixelsPerSecond) - StartPx);
	}
	// else: no view range (e.g. geometry collection with no preview animation, CacheParams.TimeRange empty).
	// Fall back to spanning the full widget width so the user still sees that the cache has data.

	FSlateDrawElement::MakeBox(
		OutDrawElements,
		LayerId + 2,
		AllottedGeometry.ToPaintGeometry(FVector2f(BarWidth, BarHeight), FSlateLayoutTransform(FVector2f(StartPx, VerticalMargin))),
		FAppStyle::GetBrush("WhiteBrush"),
		ESlateDrawEffect::None,
		BarColor
	);

	return LayerId + 2;
}

#undef LOCTEXT_NAMESPACE
