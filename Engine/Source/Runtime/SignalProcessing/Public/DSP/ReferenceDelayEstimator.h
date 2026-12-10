// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "DSP/AlignedBuffer.h"
#include "DSP/Dsp.h"
#include "Templates/UniquePtr.h"

#define UE_API SIGNALPROCESSING_API

namespace Audio
{
	class FBlockCorrelator;
	class FBiquadFilter;
}

/**
 * One-shot reference->mic delay estimator (self-calibration).
 *
 * The speaker->air->mic path delays the backing-track echo in the mic relative to the
 * known reference, by an amount that varies per device (measured ~99-128 ms on iPhones)
 * but is effectively constant within a session. This estimator recovers that delay D once
 * per session so an echo canceller can time-align the reference automatically, with no
 * hand-tuned constant.
 *
 * Fed (mic, reference) in any block size, it band-passes (80-4000 Hz) and decimates both
 * streams, accumulates a few seconds, and cross-correlates them. It LOCKS only when the
 * correlation peak clears a confidence gate (peak vs. median) AND a minimum bleed strength
 * (normalized cross-correlation) — otherwise it keeps acquiring and never reports a delay,
 * so a caller can stay in passthrough until a trustworthy D appears. Plain cross-correlation
 * is used deliberately (not GCC-PHAT, which produced a spurious zero-lag lock on real data).
 *
 * Single-threaded; intended to live inside a canceller on its audio thread.
 */
class FReferenceDelayEstimator
{
public:
	struct FSettings
	{
		// Sample rate of both the mic and the reference, in Hz.
		float SampleRate = 48000.f;

		// Upper bound on the delay to search for, in ms. Bounds both the correlation lag
		// search and the internal buffer sizes; a delay beyond this is never found.
		float MaxDelayMs = 500.f;

		// Smallest delay accepted as a real lock, in ms. Excludes the near-zero-lag region
		// (DC/common-mode leakage) from the peak search.
		float MinDelayMs = 3.f;

		// Seconds of (decimated) audio cross-correlated per acquisition attempt.
		float AcquireWindowSeconds = 3.f;

		// Integer factor the mic/reference are decimated by before correlation. The signals
		// are low-passed to 4 kHz first, so the post-decimation rate keeps the band intact
		// while shrinking the one-shot FFT. Delay resolution stays ~Decimation/SampleRate.
		int32 DecimationFactor = 4;

		// Lock gate: required ratio of the correlation peak to the median of the searched
		// lags. A real bleed peak towers over the correlation floor; noise does not.
		float MinPeakToMedian = 6.f;

		// Lock gate: required absolute normalized cross-correlation at the peak lag (bleed
		// strength). Weak/absent bleed (e.g. quiet intro, OS-AEC'd path) stays below this.
		float MinAbsNCC = 0.1f;

		// Minimum spacing between acquisition attempts, in seconds, while not yet locked.
		float ReattemptIntervalSeconds = 0.5f;

		// Stop attempting (stay unlocked for the session) after this much audio with no lock.
		float GiveUpSeconds = 30.f;
	};

	enum class EState : uint8
	{
		Acquiring,
		Locked,
	};

	UE_API explicit FReferenceDelayEstimator(const FSettings& InSettings);
	UE_API ~FReferenceDelayEstimator();

	/** Feed one block of mic + reference (mono, same SR). May transition Acquiring -> Locked. */
	UE_API void ProcessBlock(const float* InMic, const float* InReference, int32 InNumSamples);

	EState GetState() const { return State; }
	bool IsLocked() const { return State == EState::Locked; }

	/** Valid only once IsLocked(): the measured reference->mic delay, in ms. */
	float GetLockedDelayMs() const { return LockedDelayMs; }

	/** Peak-to-median ratio of the locking correlation (0 until a lock is attempted). */
	float GetConfidence() const { return LastConfidence; }

	/** Clear all state back to Acquiring (e.g. a new capture session). */
	UE_API void Reset();

private:
	// Runs one cross-correlation over the accumulated window; locks if the gates pass.
	void AttemptAcquire();

	FSettings Settings;

	float AnalysisSampleRate = 12000.f;   // SampleRate / DecimationFactor
	int32 WindowSamples = 0;              // AcquireWindowSeconds * AnalysisSampleRate
	int32 MinLagSamples = 0;             // MinDelayMs at AnalysisSampleRate
	int32 MaxLagSamples = 0;             // MaxDelayMs at AnalysisSampleRate
	int32 ReattemptSamples = 0;          // ReattemptIntervalSeconds at AnalysisSampleRate
	int32 GiveUpSamples = 0;             // GiveUpSeconds at AnalysisSampleRate
	int32 HistoryCapacity = 0;           // WindowSamples + a block of push headroom

	// Band-limit (80 Hz HPF + 4 kHz LPF, the anti-alias for decimation) per stream.
	TUniquePtr<Audio::FBiquadFilter> MicHighPass, MicLowPass;
	TUniquePtr<Audio::FBiquadFilter> RefHighPass, RefLowPass;

	// FFT-based cross-correlator over a fixed power-of-two block >= WindowSamples + MaxLagSamples.
	TUniquePtr<Audio::FBlockCorrelator> Correlator;
	int32 CorrelatorBlockSamples = 0;

	// Decimation phase counter (which input sample maps to a kept decimated sample).
	int64 InputSampleCounter = 0;

	// Sliding window of the latest WindowSamples decimated samples for each stream.
	Audio::TCircularAudioBuffer<float> MicHistory, RefHistory;

	// Decimated audio not yet correlated against, used to throttle re-attempts.
	int32 DecimatedSinceLastAttempt = 0;
	int64 TotalDecimatedProcessed = 0;
	bool bGaveUp = false;

	// Per-block scratch (full-rate filtering + decimated output).
	Audio::FAlignedFloatBuffer MicFiltered, RefFiltered;
	Audio::FAlignedFloatBuffer MicDecimated, RefDecimated;

	// Correlation scratch: contiguous windows + correlator output.
	Audio::FAlignedFloatBuffer MicWindow, RefWindow;
	Audio::FAlignedFloatBuffer CorrelationOut;

	EState State = EState::Acquiring;
	float LockedDelayMs = 0.f;
	float LastConfidence = 0.f;
};

#undef UE_API
