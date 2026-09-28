// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/SAudioToolkitAxisGridWidget.h"

#include "Rendering/DrawElements.h"
#include "Utils/AudioToolkitMenuEntryHelpers.h"

#define LOCTEXT_NAMESPACE "AudioToolkitAxisGridWidget"

namespace UE::Audio::WidgetToolkit
{
	namespace AudioToolkitAxisGridWidgetPrivate
	{
		// Returns the normalized positions (0..1, excluding the edges) of the division lines.
		TArray<float> GenerateDivisionRatios(const EAudioToolkitGridDivideMode InDivideMode, const int32 InNumDivisions)
		{
			// Clamp to [1,8] here too: the settings ClampMax metadata only bounds the editor spinbox, not Blueprint/C++ callers.
			const int32 ClampedDivisions = FMath::Clamp(InNumDivisions, 1, 8);

			int32 NumSegments = ClampedDivisions;

			if (InDivideMode == EAudioToolkitGridDivideMode::MidSplit)
			{
				NumSegments = 1 << ClampedDivisions;
			}

			TArray<float> Ratios;
			Ratios.Reserve(NumSegments - 1);

			for (int32 Index = 1; Index < NumSegments; ++Index)
			{
				Ratios.Add(static_cast<float>(Index) / static_cast<float>(NumSegments));
			}

			return Ratios;
		}
	}

	void SAudioToolkitAxisGridWidget::Construct(const FArguments& InArgs)
	{
		Settings.GridColor = InArgs._GridColor;
		Settings.GridThickness = InArgs._GridThickness;
		Settings.DesiredSize = InArgs._DesiredSize;

		Settings.Orientation = InArgs._Orientation;
		Settings.DivideMode = InArgs._DivideMode;
		Settings.NumDivisions = InArgs._NumDivisions;

		RebuildDivisionRatios();
	}

	void SAudioToolkitAxisGridWidget::SetSettings(const FAudioToolkitAxisGridWidgetSettings& InSettings)
	{
		if (!Settings.GridColor.IsBound())
		{
			Settings.GridColor = InSettings.GridColor;
		}

		if (!Settings.GridThickness.IsBound())
		{
			Settings.GridThickness = InSettings.GridThickness;
		}
		
		if (!Settings.DesiredSize.IsBound())
		{
			Settings.DesiredSize = InSettings.DesiredSize;
		}

		if (!Settings.Orientation.IsBound())
		{
			Settings.Orientation = InSettings.Orientation;
		}

		Settings.DivideMode = InSettings.DivideMode;
		Settings.NumDivisions = InSettings.NumDivisions;

		RebuildDivisionRatios();

		Invalidate(EInvalidateWidgetReason::Layout | EInvalidateWidgetReason::Paint);
	}

	void SAudioToolkitAxisGridWidget::AddContextMenuEntries(FMenuBuilder& OutMenuBuilder)
	{
		using namespace MenuEntryHelpers;

		if (!Settings.GridColor.IsBound())
		{
			AddColorMenuEntry(
				LOCTEXT("GridColorLabel", "Grid Color"),
				TAttribute<FLinearColor>::CreateSP(this, &SAudioToolkitAxisGridWidget::GetGridLinearColor),
				FOnLinearColorValueChanged::CreateSP(this, &SAudioToolkitAxisGridWidget::HandleGridColorChanged),
				AsShared(),
				OutMenuBuilder
			);
		}

		if (!Settings.GridThickness.IsBound())
		{
			FAudioToolkitSpinBoxMenuEntryParams SpinBoxParams;
			SpinBoxParams.Label = LOCTEXT("GridThicknessLabel", "Grid Thickness");
			SpinBoxParams.MinValue = 0.1f;
			SpinBoxParams.MaxValue = 10.0f;
			SpinBoxParams.Delta = 0.1f;
			SpinBoxParams.FractionalDigits = 1;
			SpinBoxParams.Value = Settings.GridThickness.Get();
			SpinBoxParams.OnValueChanged = SSpinBox<float>::FOnValueChanged::CreateSP(this, &SAudioToolkitAxisGridWidget::HandleGridThicknessChanged);

			AddSpinBoxMenuEntry(SpinBoxParams, OutMenuBuilder);
		}
	}

	FSlateColor SAudioToolkitAxisGridWidget::GetGridColor() const
	{
		return Settings.GridColor.Get();
	}

	float SAudioToolkitAxisGridWidget::GetGridThickness() const
	{
		return Settings.GridThickness.Get();
	}

	void SAudioToolkitAxisGridWidget::HandleGridColorChanged(const FLinearColor InNewColor)
	{
		Settings.GridColor = FSlateColor(InNewColor);

		Invalidate(EInvalidateWidgetReason::Paint);
	}

	void SAudioToolkitAxisGridWidget::HandleGridThicknessChanged(const float InNewValue)
	{
		Settings.GridThickness = InNewValue;

		Invalidate(EInvalidateWidgetReason::Paint);
	}

	FLinearColor SAudioToolkitAxisGridWidget::GetGridLinearColor() const
	{
		return Settings.GridColor.Get().GetSpecifiedColor();
	}

	void SAudioToolkitAxisGridWidget::RebuildDivisionRatios()
	{
		DivisionRatios = AudioToolkitAxisGridWidgetPrivate::GenerateDivisionRatios(Settings.DivideMode, Settings.NumDivisions);
	}

	FVector2D SAudioToolkitAxisGridWidget::ComputeDesiredSize(float InLayoutScaleMultiplier) const
	{
		return Settings.DesiredSize.Get();
	}

	bool SAudioToolkitAxisGridWidget::ComputeVolatility() const
	{
		return SLeafWidget::ComputeVolatility()
			|| Settings.GridColor.IsBound()
			|| Settings.GridThickness.IsBound()
			|| Settings.DesiredSize.IsBound()
			|| Settings.Orientation.IsBound();
	}

	int32 SAudioToolkitAxisGridWidget::OnPaint(const FPaintArgs& InArgs, const FGeometry& InAllottedGeometry, const FSlateRect& InCullingRect, FSlateWindowElementList& OutDrawElements, int32 InLayerId, const FWidgetStyle& InWidgetStyle, bool bInParentEnabled) const
	{
		const FVector2f LocalSize = FVector2f(InAllottedGeometry.GetLocalSize());
		const FLinearColor GridColor = InWidgetStyle.GetColorAndOpacityTint() * Settings.GridColor.Get().GetColor(InWidgetStyle);
		const ESlateDrawEffect DrawEffects = ShouldBeEnabled(bInParentEnabled) ? ESlateDrawEffect::None : ESlateDrawEffect::DisabledEffect;
		const bool bHorizontal = Settings.Orientation.Get() == Orient_Horizontal;

		LinePoints.SetNum(2);

		for (const float Ratio : DivisionRatios)
		{
			if (bHorizontal)
			{
				const float X = LocalSize.X * Ratio;
				LinePoints[0] = FVector2f(X, 0.0f);
				LinePoints[1] = FVector2f(X, LocalSize.Y);
			}
			else
			{
				const float Y = LocalSize.Y * Ratio;
				LinePoints[0] = FVector2f(0.0f, Y);
				LinePoints[1] = FVector2f(LocalSize.X, Y);
			}

			FSlateDrawElement::MakeLines(
				OutDrawElements,
				InLayerId,
				InAllottedGeometry.ToPaintGeometry(),
				LinePoints,
				DrawEffects,
				GridColor,
				true,
				Settings.GridThickness.Get()
			);
		}

		return InLayerId;
	}
}

#undef LOCTEXT_NAMESPACE
