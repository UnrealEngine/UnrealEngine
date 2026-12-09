// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Math/Color.h"
#include "Math/Vector.h"
#include "PerceptionDrawing.h"
#include "PerceptionTraceTimeline.h"
#include "Templates/Function.h"

namespace UE::VersePerception::Editor
{
	class FPerceptionTraceProvider;

	/** Seconds an engine noise's ripple takes to grow to the noise's reach. */
	constexpr double NoiseRingSeconds = 0.6;

	/** Seconds between the ripples of one instigator. */
	constexpr double NoiseRippleSpacingSeconds = 0.25;

	/** Most engine noise rings one frame draws. */
	constexpr int32 MaxNoiseRings = 64;

	/** Seconds a detector's pulse and label stay drawn after it hears something. */
	constexpr double HeardSeconds = 0.6;

	/** A horizontal ring, faded by its age: an engine noise's ripple or a detector's hearing pulse. */
	struct FNoiseRingDrawData
	{
		/** The ring's center. */
		FVector Location = FVector::ZeroVector;

		/** Radius in centimeters. */
		float Radius = 0.f;

		/** Ring and marker color, with alpha and brightness faded by age. */
		FColor Color = FColor::White;

		/** Line thickness, thinned by age. */
		float Thickness = 0.f;

		/** Seconds from the noise to the scrub time. */
		double Age = 0.0;
	};

	/** Text the overlay draws at a world location projected to the screen. */
	struct FOverlayLabel
	{
		/** World location the text is anchored at. */
		FVector Location = FVector::ZeroVector;

		/** Lines of text, top to bottom. */
		TArray<FString> Lines;

		/** Text color. */
		FColor Color = FColor::White;

		/** Whether the text is centered above Location; otherwise it starts beside it. */
		bool bAbove = false;

		/** Lines of other labels above the same location that this one is drawn above. */
		int32 StackedLines = 0;
	};

	/** Everything the Rewind Debugger overlay draws at one scrub time. */
	struct FOverlayFrame
	{
		/** Sight cones, flagged alert when their detector has an active detection. */
		TArray<FSightConeDrawData> Cones;

		/** Spatial volumes drawn from their collision. */
		TArray<FVolumeDrawData> Volumes;

		/** Detection lines and edge-only volume outlines. */
		TArray<FLineDrawData> Lines;

		/** Participant markers; detected emitters are ringed in their sense color. */
		TArray<FMarkerDrawData> Markers;

		/** Viewport text above alerted detectors and beside detected emitters. */
		TArray<FOverlayLabel> Labels;

		/** Ripples of recent engine noises, newest first, at most MaxNoiseRings. */
		TArray<FNoiseRingDrawData> NoiseRings;

		/** Pulses around detectors that heard something in the last HeardSeconds. */
		TArray<FNoiseRingDrawData> HeardPulses;
	};

	/** Whether ObjectId exists at the scrub time being built. */
	using FObjectAliveFilter = TFunctionRef<bool(uint64 ObjectId)>;

	/** Whether ObjectId belongs to the entity being debugged. */
	using FObjectSelectedFilter = TFunction<bool(uint64 ObjectId)>;

	/**
	 * Builds the overlay for ScrubTime. IsAlive skips participants outside their recorded lifetime, ResolveName names objects that have no recorded label, and bDrawNoises adds engine noise rings.
	 * When IsSelected is set, only the selected entity's cones, volumes, markers, pulses and ripples are drawn. Every active detection line is still drawn, dimmed when the selected entity is not part of it.
	 */
	void BuildOverlayFrame(const FPerceptionTraceProvider& Provider, double ScrubTime, FObjectAliveFilter IsAlive, FObjectNameResolver ResolveName, FOverlayFrame& OutFrame, bool bDrawNoises = true,
		const FObjectSelectedFilter& IsSelected = nullptr);

	/** Appends the ring's segments and its center marker. */
	void AppendNoiseRingDrawData(const FNoiseRingDrawData& Ring, TArray<FLineDrawData>& OutLines, TArray<FMarkerDrawData>& OutMarkers);
}
