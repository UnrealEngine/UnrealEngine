// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Math/Color.h"
#include "Rendering/RenderingCommon.h"
#include "Settings/AudioToolkitAxisGridWidgetSettings.h"
#include "Settings/AudioToolkitContextMenuLayoutSettings.h"
#include "Utils/AudioToolkitAxisGridUtils.h"
#include "Widgets/SLeafWidget.h"

#define UE_API AUDIOWIDGETTOOLKITCORE_API

class FMenuBuilder;

namespace UE::Audio::WidgetToolkit
{
	/**
	 * A simple grid of division lines along one axis: evenly or midpoint split, or placed by a line source such as a
	 * ruler's hashes. Optional minor lines subdivide the gaps.
	 */
	class SAudioToolkitAxisGridWidget : public SLeafWidget
	{
	public:
		SLATE_BEGIN_ARGS(SAudioToolkitAxisGridWidget)
			: _GridColor(AxisGridWidgetSettingsDefaults::GetDefaultGridColor())
			, _GridThickness(AxisGridWidgetSettingsDefaults::GridThickness)
			, _DesiredSize(AxisGridWidgetSettingsDefaults::GetDefaultDesiredSize())
			, _MinorGridColor(AxisGridWidgetSettingsDefaults::GetDefaultMinorGridColor())
			, _Orientation(TEnumAsByte<EOrientation>(Orient_Horizontal))
			, _DivideMode(AxisGridWidgetSettingsDefaults::DivideMode)
			, _NumDivisions(AxisGridWidgetSettingsDefaults::NumDivisions)
			, _NumMinorDivisions(AxisGridWidgetSettingsDefaults::NumMinorDivisions)
		{}
			// Style
			SLATE_ATTRIBUTE(FSlateColor, GridColor)
			SLATE_ATTRIBUTE(float, GridThickness)
			SLATE_ATTRIBUTE(FVector2D, DesiredSize)
			SLATE_ATTRIBUTE(FSlateColor, MinorGridColor)

			// Behavior
			SLATE_ATTRIBUTE(TEnumAsByte<EOrientation>, Orientation)
			SLATE_ARGUMENT(EAudioToolkitGridDivideMode, DivideMode)
			SLATE_ARGUMENT(int32, NumDivisions)
			SLATE_ARGUMENT(int32, NumMinorDivisions)
		SLATE_END_ARGS()

		UE_API void Construct(const FArguments& InArgs);

		// Pushes the style + behavior fields from a settings struct (used by the UMG wrapper). Only overwrites fields that are not caller-bound.
		UE_API void SetSettings(const FAudioToolkitAxisGridWidgetSettings& InSettings);

		// Appends this widget's editable options to a context menu, skipping caller-bound settings. Sections are the caller's responsibility.
		UE_API void AddContextMenuEntries(FMenuBuilder& OutMenuBuilder, const FAudioToolkitContextMenuLayoutSettings& InLayout = {});

		// Current grid line color.
		UE_API FSlateColor GetGridColor() const;

		// Current grid line thickness, in screen pixels; lines draw it rounded to a whole number, at least one.
		UE_API float GetGridThickness() const;

		// Places the lines where InLineSource says, in place of the divide mode; an unbound source restores the divide mode.
		// The source runs on every paint, on the game thread, and makes the grid volatile, so it repaints every frame; that
		// lets it follow state the grid cannot see, such as a ruler's hashes.
		UE_API void SetLineSource(FAudioToolkitGridLineSource InLineSource);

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

		// Values the context menu resets to: the last ones constructed or pushed through the settings.
		FSlateColor AuthoredGridColor;
		float AuthoredGridThickness = 1.0f;

		// Draws one line per ratio across the widget.
		void DrawLines(const TArray<float>& InRatios, const FGeometry& InAllottedGeometry, FSlateWindowElementList& OutDrawElements, int32 InLayerId, ESlateDrawEffect InDrawEffects, const FLinearColor& InColor) const;

		// Division line positions (0..1), recomputed only when settings change, not per paint.
		TArray<float> DivisionRatios;

		FAudioToolkitGridLineSource LineSource;

		// Reused across paints to avoid a per-frame allocation.
		mutable TArray<FVector2f> LinePoints;
		mutable TArray<float> SourceRatios;
		mutable TArray<float> MinorRatios;
	};
}

#undef UE_API
