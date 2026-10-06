// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Math/Color.h"
#include "Settings/AudioToolkitAxisGridWidgetSettings.h"
#include "Widgets/SLeafWidget.h"

#define UE_API AUDIOWIDGETTOOLKITCORE_API

class FMenuBuilder;

namespace UE::Audio::WidgetToolkit
{
	/**
	 * A simple grid of evenly- or midpoint-split division lines along one axis.
	 */
	class SAudioToolkitAxisGridWidget : public SLeafWidget
	{
	public:
		SLATE_BEGIN_ARGS(SAudioToolkitAxisGridWidget)
			: _GridColor(AxisGridWidgetSettingsDefaults::GetDefaultGridColor())
			, _GridThickness(AxisGridWidgetSettingsDefaults::GridThickness)
			, _DesiredSize(AxisGridWidgetSettingsDefaults::GetDefaultDesiredSize())
			, _Orientation(TEnumAsByte<EOrientation>(Orient_Horizontal))
			, _DivideMode(AxisGridWidgetSettingsDefaults::DivideMode)
			, _NumDivisions(AxisGridWidgetSettingsDefaults::NumDivisions)
		{}
			// Style
			SLATE_ATTRIBUTE(FSlateColor, GridColor)
			SLATE_ATTRIBUTE(float, GridThickness)
			SLATE_ATTRIBUTE(FVector2D, DesiredSize)

			// Behavior
			SLATE_ATTRIBUTE(TEnumAsByte<EOrientation>, Orientation)
			SLATE_ARGUMENT(EAudioToolkitGridDivideMode, DivideMode)
			SLATE_ARGUMENT(int32, NumDivisions)
		SLATE_END_ARGS()

		UE_API void Construct(const FArguments& InArgs);

		// Pushes the style + behavior fields from a settings struct (used by the UMG wrapper). Only overwrites fields that are not caller-bound.
		UE_API void SetSettings(const FAudioToolkitAxisGridWidgetSettings& InSettings);

		// Appends this widget's editable options to a context menu, skipping caller-bound settings. Sections are the caller's responsibility.
		UE_API void AddContextMenuEntries(FMenuBuilder& OutMenuBuilder);

		// Current grid line color.
		UE_API FSlateColor GetGridColor() const;

		// Current grid line thickness, in slate units.
		UE_API float GetGridThickness() const;

		// SWidget interface overrides
		UE_API virtual int32 OnPaint(const FPaintArgs& InArgs, const FGeometry& InAllottedGeometry, const FSlateRect& InCullingRect, FSlateWindowElementList& OutDrawElements, int32 InLayerId, const FWidgetStyle& InWidgetStyle, bool bInParentEnabled) const override;
		UE_API virtual FVector2D ComputeDesiredSize(float InLayoutScaleMultiplier) const override;
		UE_API virtual bool ComputeVolatility() const override;

	private:
		// Context-menu handlers.
		void HandleGridColorChanged(const FLinearColor InNewColor);
		void HandleGridThicknessChanged(const float InNewValue);

		// Live colour the menu swatch binds to.
		FLinearColor GetGridLinearColor() const;

		// Recomputes DivisionRatios from the current DivideMode/NumDivisions. Call after Settings change.
		void RebuildDivisionRatios();

		FAudioToolkitAxisGridWidgetSettingsSlate Settings;

		// Division line positions (0..1), recomputed only when settings change, not per paint.
		TArray<float> DivisionRatios;

		// Reused across paints to avoid a per-frame allocation.
		mutable TArray<FVector2f> LinePoints;
	};
}

#undef UE_API
