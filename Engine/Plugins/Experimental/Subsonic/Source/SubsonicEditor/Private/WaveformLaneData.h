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
	// height downward from where EnvelopeAtPress had it. A fade's length follows the inner end of its ramp, so
	// moving right lengthens a fade-in and shortens a fade-out, and stays within the window; a stored fade longer than
	// the window is measured from the window's length, though EvaluateGain and the outline use the stored length. The
	// level follows the vertical travel, so its outline moves with the pointer, within 0 and gain 2; a level already above 2 holds until
	// the pointer moves below gain 2, then follows it. A window bound stays between the wave's start or end
	// and WaveformLaneMinWindowSeconds short of the other bound; an end reaching the wave's end reads -1, as
	// FWaveformLaneEnvelope::EndSeconds has it.
	float DragWaveformLaneHandle(EWaveformLaneHandle Handle, const FWaveformLaneEnvelope& EnvelopeAtPress, float DurationSeconds, float DeltaSeconds, float DeltaYFraction);

	// What a drag starting at TimeSeconds edits. Within PaddingSeconds of a window bound, its bar: the bound while
	// that side's fade is present, the fade while it is zero, so the first drag off a bar draws the fade out; an empty
	// window has no room to fade, so its bars always take the bound. Past the bar, a present fade's ramp, reaching at
	// least PaddingSeconds and that much beyond the ramp's inner end.
	// Where both sides claim the time, the nearer bound decides. Elsewhere inside the window, between the ramps,
	// the level; unset outside it.
	TOptional<EWaveformLaneHandle> FindWaveformLaneHandleAt(const FWaveformLaneEnvelope& Envelope, float DurationSeconds, float TimeSeconds, float PaddingSeconds);
} // namespace UE::Subsonic::Editor
