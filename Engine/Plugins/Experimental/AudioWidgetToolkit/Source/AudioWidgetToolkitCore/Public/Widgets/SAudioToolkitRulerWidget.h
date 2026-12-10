// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Internationalization/CulturePointer.h"
#include "Internationalization/Text.h"
#include "Misc/Attribute.h"
#include "Settings/AudioToolkitRulerSettings.h"
#include "Types/SlateEnums.h"
#include "Utils/AudioToolkitRulerTicks.h"
#include "Utils/AudioToolkitValueMapper.h"
#include "Widgets/SLeafWidget.h"

#define UE_API AUDIOWIDGETTOOLKITCORE_API

namespace UE::Audio::WidgetToolkit
{
	/**
	 * Hash lines with value labels beside a bar. The owner pushes a copy of its value mapper and the travel insets
	 * that line the ruler's travel span up with its own, so each hash sits where the owner draws that value.
	 * The parent sizes the travel axis; the ruler only asks for its cross-axis room. Labels center on their hashes,
	 * so the end labels can paint up to GetLabelOverhang past the ruler's ends; the owner reserves that room.
	 */
	class SAudioToolkitRulerWidget : public SLeafWidget
	{
	public:
		SLATE_BEGIN_ARGS(SAudioToolkitRulerWidget)
			: _Orientation(TEnumAsByte<EOrientation>(Orient_Vertical))
		{}
			SLATE_ARGUMENT(FAudioToolkitRulerSettings, Settings)

			// Travel axis: bottom-to-top when vertical, left-to-right when horizontal.
			SLATE_ATTRIBUTE(TEnumAsByte<EOrientation>, Orientation)

			// Units appended to the labels when the settings ask for them.
			SLATE_ATTRIBUTE(FText, UnitsText)
		SLATE_END_ARGS()

		UE_API void Construct(const FArguments& InArgs);

		UE_API void SetSettings(const FAudioToolkitRulerSettings& InSettings);

		// Copies the owner's mapper; call again whenever the owner reconfigures its mapping, range, grid, or custom curve.
		UE_API void SetMapper(const FAudioToolkitValueMapper& InMapper);

		// Distance from the ruler's travel-start and travel-end edges to the owner's travel span, as fractions of the
		// ruler's travel-axis length (owners whose span scales with their length compute these once, outside layout).
		UE_API void SetTravelInsets(float InStartInsetFraction, float InEndInsetFraction);

		UE_API void SetOrientation(const TAttribute<TEnumAsByte<EOrientation>>& InOrientation);
		UE_API void SetUnitsText(const TAttribute<FText>& InUnitsText);

		// Replaces the default label number formatting; an unbound formatter restores it. Hash selection measures the
		// formatted labels, so wider labels can leave fewer hashes. Labels are cached, so set the formatter again when
		// state it reads changes.
		UE_API void SetLabelFormatter(FAudioToolkitRulerLabelFormatter InLabelFormatter);

		// How far a centered end label can paint past each end of the travel axis: half the widest label along it.
		UE_API float GetLabelOverhang() const;

		// Fills OutFractions with each hash's position as a fraction of InLength, from the travel-start edge (bottom when
		// vertical, left when horizontal), building the hashes for that length the way a paint would. Lets a grid line up
		// with the hashes when it shares the ruler's travel length. At the length the ruler last painted at it reads the
		// ruler's own hash cache; any other length builds the hashes aside on each call, leaving the ruler's cache alone.
		UE_API void GetHashTravelFractions(float InLength, TArray<float>& OutFractions) const;

		// SWidget interface overrides
		UE_API virtual int32 OnPaint(const FPaintArgs& InArgs, const FGeometry& InAllottedGeometry, const FSlateRect& InCullingRect, FSlateWindowElementList& OutDrawElements, int32 InLayerId, const FWidgetStyle& InWidgetStyle, bool bInParentEnabled) const override;
		UE_API virtual FVector2D ComputeDesiredSize(float InLayoutScaleMultiplier) const override;
		UE_API virtual bool ComputeVolatility() const override;

	private:
		// Rebuilds CachedTicks when the length, orientation, units, culture, or any pushed input changed since the last
		// build, and invalidates layout when the rebuilt labels change the largest label size (which a length change can
		// only grow).
		void RefreshTickCache(float InWidgetLength, EOrientation InOrientation) const;

		// The hashes and labels for a widget InWidgetLength long, without touching the cache.
		TArray<FAudioToolkitRulerTick> BuildTicks(float InWidgetLength, EOrientation InOrientation, const FString& InUnitsSuffix) const;

		// Largest label width and height among the last built labels and the range-end labels.
		FVector2f ComputeLargestLabelSize() const;

		// Units suffix for the labels; empty unless the settings show label units.
		FString ResolveUnitsSuffix() const;

		void MarkTicksDirty(EInvalidateWidgetReason InReason);

		FAudioToolkitRulerSettings Settings;
		FAudioToolkitValueMapper Mapper;

		float TravelStartInsetFraction = 0.0f;
		float TravelEndInsetFraction   = 0.0f;

		TAttribute<TEnumAsByte<EOrientation>> Orientation;
		TAttribute<FText> UnitsText;
		FAudioToolkitRulerLabelFormatter LabelFormatter;

		// Tick cache, rebuilt at paint time; bound attributes are resolved and compared on every paint.
		mutable TArray<FAudioToolkitRulerTick> CachedTicks;

		// Measured label size per CachedTicks entry; empty when labels are hidden.
		mutable TArray<FVector2f> CachedLabelSizes;

		mutable FVector2f CachedTickLabelSize = FVector2f::ZeroVector;
		mutable bool bTicksDirty = true;
		mutable float CachedWidgetLength = 0.0f;
		mutable EOrientation CachedOrientation = Orient_Vertical;
		mutable FString CachedUnitsSuffix;
		mutable FCulturePtr CachedCulture;
	};
}

#undef UE_API
