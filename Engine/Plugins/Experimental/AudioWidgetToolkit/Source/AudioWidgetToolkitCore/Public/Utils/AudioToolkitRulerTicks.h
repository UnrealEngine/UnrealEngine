// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Templates/Function.h"
#include "Utils/AudioToolkitValueMapper.h"

#define UE_API AUDIOWIDGETTOOLKITCORE_API

namespace UE::Audio::WidgetToolkit
{
	// One ruler hash. Travel coordinates are slate units from the widget's travel-start edge (bottom when vertical, left when horizontal).
	struct FAudioToolkitRulerTick
	{
		float Value = 0.0f;

		// Mapper travel fraction of Value (0..1 over the inset travel span).
		float NormalizedPosition = 0.0f;

		// Hash center along the travel axis.
		float HashTravelPosition = 0.0f;

		FString Label;

		// Label interval along the travel axis, centered on the hash; end labels can overhang the widget by half a label.
		float LabelTravelStart = 0.0f;
		float LabelTravelExtent = 0.0f;
	};

	struct FAudioToolkitRulerTickParams
	{
		// Widget length along the travel axis, in slate units.
		float WidgetLength = 0.0f;

		// Distance from each widget edge to the travel span's ends, in slate units.
		float TravelStartInset = 0.0f;
		float TravelEndInset = 0.0f;

		// Value spacing, anchored at 0; <= 0 picks a round spacing from the available length.
		float Step = 0.0f;

		// Minimum distance between kept hashes, in slate units; values below 1 are treated as 1.
		float MinSpacing = 10.0f;

		// When set, labels take travel-axis room and overlapping labels drop their hash.
		bool bShowLabels = true;

		// Appended to every label after a space; empty for none.
		FString UnitsSuffix;
	};

	/**
	 * Builds the hashes for a ruler beside a widget driven by InMapper, positioned by the mapper without grid snapping.
	 * Auto spacing takes the finest round step (grid multiples for discrete mappers) whose hashes and labels all fit, so
	 * the scale stays even; where no round step fits evenly (a mapping that compresses part of the range), and for fixed
	 * steps and continuous Frequency decades (1-2-5), candidates are thinned roundest-first so no two hashes sit closer
	 * than MinSpacing and no labels overlap.
	 * InMeasureLabelExtent returns a label's extent along the travel axis. Returns ticks sorted by travel position;
	 * empty when the travel span or the value range is empty.
	 */
	UE_API TArray<FAudioToolkitRulerTick> BuildRulerTicks(const FAudioToolkitValueMapper& InMapper, const FAudioToolkitRulerTickParams& InParams, TFunctionRef<float(const FString&)> InMeasureLabelExtent);

	// Label text for a hash value. Frequency labels size their decimals per value and abbreviate thousands ("2.5k");
	// other mappings print InDecimals (0..3) fixed decimals. Values that round to zero print as "0".
	UE_API FString FormatRulerLabel(double InValue, int32 InDecimals, EAudioToolkitValueMapping InMapping, const FString& InUnitsSuffix);
}

#undef UE_API
