// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "Math/Vector2D.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"

namespace UE::Subsonic::Editor
{
	// Per-channel min/max peaks for one waveform lane, one entry per bin.
	struct FWaveformLanePeaks
	{
		TArray<float> Maxs;
		TArray<float> Mins;
	};

	// Fixed-resolution peak data for one sound, built once and cached by FSoundWaveLaneDataCache.
	struct FWaveformLaneData
	{
		static constexpr int32 MaxPeakBins = 2048;

		// Source-PCM magnitude treated as clipped. Samples are divided by 32767, so positive full scale reads exactly
		// 1.0 and negative full scale slightly past -1.0; the threshold sits about 33 sample steps below full scale, so
		// peaks just short of it count as clipped too.
		static constexpr float ClipThreshold = 0.999f;

		bool bHasClipping = false;
		TArray<FWaveformLanePeaks> Channels;
		float DurationSeconds = 0.0f;
		uint32 SampleRate = 0;
	};

	// Bins interleaved PCM into fixed-resolution per-channel min/max peaks via
	// SampledSequenceDrawingUtils::GroupInterleavedSamplesIntoMinMaxBins. Pure; safe to call off
	// the game thread.
	TSharedRef<FWaveformLaneData> BuildWaveformLaneData(
		TConstArrayView<int16> InterleavedPcm,
		int32 NumChannels,
		uint32 SampleRate,
		int32 NumBins = FWaveformLaneData::MaxPeakBins);

	// True when a bin draws in the clip colour: the source bin already clipped, or Gain pushes either
	// peak to full scale.
	bool IsWaveformBinClipped(float BinMax, float BinMin, float Gain);

	// Per-lane playback envelope applied to drawn bar height; does not affect the underlying peaks.
	struct FWaveformLaneEnvelope
	{
		float EndSeconds = -1.0f; // < 0: full duration
		float FadeInSeconds = 0.0f;
		float FadeOutSeconds = 0.0f;
		float LevelLinear = 1.0f;
		float StartSeconds = 0.0f;

		// Linear gain at TimeSeconds: 0 outside [StartSeconds, EndSeconds], ramped across
		// Fade In/Out, else LevelLinear. EndSeconds < 0 resolves against DurationSeconds, and both
		// bounds clamp to the wave, as the generator clamps them.
		float EvaluateGain(float TimeSeconds, float DurationSeconds) const;
	};

	// The window within the wave: a negative end is the wave's end, both bounds clamp to [0, DurationSeconds], and
	// the end never comes before the start. An end of exactly 0 is an empty window, not "to the end".
	void GetWaveformLaneWindowBounds(const FWaveformLaneEnvelope& Envelope, float DurationSeconds, float& OutStartSeconds, float& OutEndSeconds);

	// Envelope's gain outline as (seconds, linear gain) points in drawing order: 0 at the window's start, up
	// the fade-in, along the level, down the fade-out, and 0 at the window's end. Exact while the fades leave
	// room for the level; sampled where they overlap, since overlapping fades multiply into a curve. Empty for
	// a non-positive duration.
	TArray<FVector2f> BuildWaveformEnvelopeOutline(const FWaveformLaneEnvelope& Envelope, float DurationSeconds);

	// How far down the wave, as a fraction of its height, the outline draws LevelLinear, as the mock maps it: zero
	// gain just above the bottom edge, unity on the centre line, and gain 2 (about +6 dB) near the top. A gain
	// outside those pins to the nearer one.
	float GetWaveformLaneEnvelopeY(float LevelLinear);

	// The level whose outline sits YFraction down the wave: GetWaveformLaneEnvelopeY's inverse, within 0 and 2.
	float GetWaveformLaneEnvelopeLevel(float YFraction);

	// The shortest window a drag leaves, so the bounds never meet and a drag never empties the window.
	constexpr float WaveformLaneMinWindowSeconds = 0.01f;

	// What a drag on the lane edits: a fade's length, the envelope's level, or where the window starts or ends.
	enum class EWaveformLaneHandle : uint8
	{
		FadeIn,
		FadeOut,
		Level,
		WindowStart,
		WindowEnd
	};

	// Handle's value after a drag that travelled DeltaSeconds along the timeline and DeltaYFraction of the wave's
	// height downward from where EnvelopeAtPress had it. A fade's length follows the inner end of its ramp, where its box
	// sits, so moving right lengthens a fade-in and shortens a fade-out, and stays within the window; a stored fade longer
	// than the window is measured from the window's length, though EvaluateGain and the outline use the stored length. The
	// level scales with its drawn level, which follows the vertical travel within 0 and gain 2: a level in that range moves
	// with the pointer, and one above it, drawn pinned at gain 2, holds as the pointer moves up and falls in proportion as
	// it moves down. A window bound stays between the wave's start or end and WaveformLaneMinWindowSeconds short of the
	// other bound; an end reaching the wave's end reads -1, as FWaveformLaneEnvelope::EndSeconds has it.
	float DragWaveformLaneHandle(EWaveformLaneHandle Handle, const FWaveformLaneEnvelope& EnvelopeAtPress, float DurationSeconds, float DeltaSeconds, float DeltaYFraction);

	// Where a lane centers the box that drags Handle, in pixels within a wave area of WaveSize. Every box sits at the
	// level's height (see GetWaveformLaneEnvelopeY): the fade-in box at the inner end of its ramp, the fade-out box at the
	// inner end of its own, and the level's box midway between them. A fade longer than the window ends at the window's far
	// bound, as the outline draws it. Unset for a window bound, which has a bar instead, for an empty window, which has no
	// room to fade and whose bars take every press (see FindWaveformLaneHandleAt), and for a non-positive duration.
	TOptional<FVector2f> GetWaveformLaneBoxCenter(EWaveformLaneHandle Handle, const FWaveformLaneEnvelope& Envelope, float DurationSeconds, FVector2f WaveSize);

	// What a press at LocalPosition, in pixels within a wave area of WaveSize, drags: the box (see GetWaveformLaneBoxCenter)
	// whose center lies within ReachPixels across each axis, the nearest if several do, else the window bound whose bar lies
	// within ReachPixels across, the nearer if both do, or the one on the press's side where they meet. A zero fade's box
	// sits on its bar, so a press on the box draws the fade out while a press elsewhere on the bar moves the bound. An empty
	// window has no room to fade, so its bars take every press. Unset elsewhere, and for a non-positive duration.
	TOptional<EWaveformLaneHandle> FindWaveformLaneHandleAt(const FWaveformLaneEnvelope& Envelope, float DurationSeconds, FVector2f LocalPosition, FVector2f WaveSize, float ReachPixels);
} // namespace UE::Subsonic::Editor
