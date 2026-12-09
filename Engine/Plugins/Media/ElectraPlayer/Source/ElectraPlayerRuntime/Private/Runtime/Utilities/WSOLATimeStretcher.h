// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "DSP/AlignedBuffer.h"
#include "Math/VectorRegister.h"

/**
 * FWSOLATimeStretcher - real-time streaming time-scale modification via WSOLA
 * (Verhelst & Roelands 1993): changes audio DURATION (slow/fast) without changing pitch.
 * Time domain, no FFT.
 *
 * How it works: input is sliced into overlapping frames; output frames are placed at a fixed
 * synthesis hop Hs and Hann-windowed + overlap-added, while the input analysis hop Ha = Hs*ratio
 * sets the duration. Each frame is aligned to the previous frame's natural continuation by
 * normalized cross-correlation, preserving the local period (hence pitch).
 *
 * Transient preservation (on by default): onsets are copied through once instead of repeated
 * (the flam/echo plain WSOLA produces when slowing). Duration-neutral - the extra input consumed
 * at an onset is banked as debt and repaid by stretching the following steady region; debt is
 * bounded, so it can neither starve nor drift the output.
 *
 * Ratio = playback speed, clamped to [0.25, 4.0]: >1 faster/shorter, <1 slower/longer; output
 * length ~ input/ratio. All public counts are FRAMES (one sample per channel).
 *
 * Passthrough (control) channels: the last m of the channels may hold control data, not audio.
 * They are time-warped by the same skip/duplication but block-copied verbatim (never windowed,
 * blended, or interpolated); analysis uses only the first n = total-m channels. m may be 0; there
 * is always >= 1 processed channel. Caller orders channels audio-first; output keeps that order.
 *
 * Streaming, single-threaded (host synchronizes): Initialize -> SetSpeedRatio -> PushFrames, then
 * GetNumAvailableFrames / GetProcessedSamples / ConsumeFrames; Flush at end of stream.
 */
class FWSOLATimeStretcher
{
public:
	FWSOLATimeStretcher() = default;

	/**
	 * Configure for a stream and allocate buffers; resets state. InNumPassthroughChannels =
	 * trailing copy-only channels, clamped to [0, InNumChannels-1] (>= 1 processed channel).
	 */
	void Initialize(int32 InSampleRate, int32 InNumChannels, int32 InNumPassthroughChannels = 0);

	bool IsInitialized() const { return NumChannels > 0 && SampleRate > 0; }

	/** Set playback speed, clamped to [0.25, 4.0]. Applies to input pushed after this call. */
	void SetSpeedRatio(float InRatio);
	float GetSpeedRatio() const { return SpeedRatio; }

	/** Enable/disable transient preservation (on by default; duration-neutral, see class doc). */
	void SetTransientPreservation(bool bEnable) { bPreserveTransients = bEnable; }
	bool GetTransientPreservation() const { return bPreserveTransients; }

	/**
	 * Push interleaved input frames; processes greedily once enough lookahead is buffered.
	 * @param InInterleaved  >= InNumFrames * NumChannels floats (may be null iff InNumFrames == 0).
	 */
	void PushFrames(const float* InInterleaved, int32 InNumFrames);

	/** Output frames ready to read. */
	int32 GetNumAvailableFrames() const;

	/**
	 * Contiguous interleaved output; GetNumAvailableFrames()*NumChannels floats valid. Invalidated
	 * by the next PushFrames/ConsumeFrames/Flush/Reset/Initialize. Null when nothing is available.
	 */
	const float* GetProcessedSamples() const;

	/**
	 * Parallel array (one double/frame): the nominal INPUT-frame index each output frame maps to.
	 * Monotonic within a stream (resets at Flush); drifts from the true position if transients on.
	 */
	const double* GetInputFrameMap() const;

	/** Release InNumFrames of output (<= GetNumAvailableFrames()), advancing the FIFO and map. */
	void ConsumeFrames(int32 InNumFrames);

	/** Drain the tail at end of stream; the produced tail is then available via GetProcessedSamples(). */
	void Flush();

	/** Clear buffered/pending audio and state; keeps configuration and ratio. */
	void Reset();

	int32 GetNumChannels() const { return NumChannels; }
	int32 GetNumPassthroughChannels() const { return NumPassthroughChannels; }
	int32 GetNumProcessedChannels() const { return NumProcessChannels; }
	int32 GetSampleRate() const { return SampleRate; }

	/** Approximate algorithmic latency in frames (~ tolerance + window). */
	int32 GetLatencyInFrames() const { return ToleranceSamples + WindowSize; }

	static constexpr float MinRatio = 0.25f;
	static constexpr float MaxRatio = 4.0f;

private:
	FWSOLATimeStretcher(const FWSOLATimeStretcher&) = delete;

	// --- Configuration ---
	int32 SampleRate = 0;
	int32 NumChannels = 0;             // total interleaved channels.
	int32 NumPassthroughChannels = 0;  // trailing copy-only control channels.
	int32 NumProcessChannels = 0;      // leading analyzed + WSOLA-processed channels (total - passthrough).
	float SpeedRatio = 1.0f;
	bool bPreserveTransients = true;

	// --- Algorithm parameters (derived in Initialize) ---
	int32 WindowSize = 0;           // N (even).
	int32 SynthesisHop = 0;         // Hs = N/2.
	int32 OverlapLength = 0;        // L = N - Hs = Hs; correlation/template length.
	int32 ToleranceSamples = 0;     // similarity-search half-width.
	int32 OnsetEnvSamples = 0;      // onset energy-envelope window.
	int32 OnsetHistorySamples = 0;  // onset preceding-average window (also the min retained history).
	float OnsetPowerRatio = 0.0f;   // TransientRatioDb as a power ratio (precomputed).
	float OnsetFloorDensity = 0.0f; // near-silence energy-density floor (precomputed).

	// --- Precomputed ---
	Audio::FAlignedFloatBuffer HannWindow;   // length N.

	// --- Per-channel planar buffers ---
	TArray<Audio::FAlignedFloatBuffer> InputCh;   // input history, ALL channels.
	TArray<Audio::FAlignedFloatBuffer> OlaAccum;  // OLA accumulator, processed channels, length N.
	TArray<Audio::FAlignedFloatBuffer> Template;  // per-channel natural continuation, length L.

	// --- Shared buffers ---
	Audio::FAlignedFloatBuffer OlaWeight;    // summed window weights, length N.
	Audio::FAlignedFloatBuffer OutFifo;      // interleaved output FIFO.
	TArray<double> InMap;                    // nominal input-frame index per output frame (parallel to OutFifo).

	// --- Scratch (sized to NumChannels) ---
	TArray<float*> ScratchChannelPtrs;       // per-emit source pointers (OLA accum for processed, input for passthrough).
	TArray<float> TemplateEnergy;            // per-channel Template energy (for per-channel NCC).
	TArray<double> SearchEnergyPrefix;       // per-channel prefix sum-of-squares over the search span (candidate NCC energy in O(1)).
	int32 SearchPrefixStride = 0;            // per-channel stride into SearchEnergyPrefix.

	// --- Cursors / state ---
	int32 ValidInputFrames = 0;   // logical length of InputCh.
	double InputReadPos = 0.0;    // fractional analysis cursor (frames) into InputCh.
	int32 OutReadOffset = 0;      // read start (interleaved samples) in OutFifo.
	int32 OutWritePos = 0;        // write end (interleaved samples) in OutFifo.
	int32 InMapReadOffset = 0;    // read start (frames) in InMap (== OutReadOffset / NumChannels).
	int32 InMapWritePos = 0;      // write end (frames) in InMap (== OutWritePos / NumChannels).
	double NominalInputPos = 0.0; // absolute nominal input position; advances by Hs*ratio per hop.
	int32 DrainLimitFrames = 0x7fffffff; // analysis-position ceiling while draining.
	int32 LastProcessedP = 0;     // last frame's analysis position (for the flush-tail control copy).
	bool bHaveTemplate = false;

	// --- Transient state ---
	int32 TransientGuardUntil = 0; // suppress onset detection/search below this input frame.
	double TransientDebt = 0.0;    // input consumed beyond nominal by onset preservation, repaid gradually.

	// --- Internal helpers ---
	void ProcessAvailable(bool bDraining);
	void ProcessOneFrame();
	float ScoreOffset(int32 Pos, int32 Base) const; // per-channel NCC summed across processed channels (candidate energy from SearchEnergyPrefix).
	int32 FindBestOffset(int32 Nominal);            // builds SearchEnergyPrefix for the frame, so non-const.
	bool DetectTransient(int32 FromFrame, int32 SearchTo, int32& OutOnsetFrame) const;
	void EmitSynthesisHop(int32 ControlSrcPos);     // processed from OlaAccum, passthrough block-copied from ControlSrcPos.
	void CompactInput();
	void CompactOutput();
	int32 RequiredLookaheadFrames() const { return ToleranceSamples + WindowSize; }

	// --- Tuning constants ---
	static constexpr float WindowMs = 20.0f;         // window length (ratio-independent).
	static constexpr float ToleranceMs = 12.0f;      // search half-width.
	static constexpr int32 MinWindow = 256;          // window floor for low sample rates.
	static constexpr float Epsilon = 1.0e-8f;        // normalization floor.
	static constexpr float TransientRatioDb = 9.0f;  // onset threshold (energy-density rise).
	static constexpr float TransientEnvMs = 4.0f;    // onset energy-envelope window.
	static constexpr float DebtRepayFraction = 0.5f; // max debt repaid per hop (keeps advance in [0.5, 1.5]*Ha).
	static constexpr int32 SearchDecimation = 4;     // coarse search stride, then refine (speed vs exactness).

	// --- Static SIMD / buffer helpers ---
	static float HorizontalSum(const VectorRegister4Float& V);
	static void MultiplyAddInPlace(float* RESTRICT Dst, const float* RESTRICT Src, const float* RESTRICT Mul, int32 Count);
	static void AddInPlace(float* RESTRICT Dst, const float* RESTRICT Src, int32 Count);
	static float DotProduct(const float* RESTRICT A, const float* RESTRICT B, int32 Count);
	static float SumEnergyAcrossChannels(const TArray<Audio::FAlignedFloatBuffer>& Ch, int32 NumCh, int32 Start, int32 Count);
	static void EnsureNum(Audio::FAlignedFloatBuffer& Buffer, int32 RequiredNum);
};
