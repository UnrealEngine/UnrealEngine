// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DSP/SpectralPitchShifter.h"
#include "DSP/Dsp.h"
#include "SpectralPitchShifterInternal.h"

namespace Audio
{

// Pitch/speed envelope. Values passed to the setters are clamped (not rejected) to these
// bounds. Pitch is clamped in semitones (its caller-facing unit) then converted to a
// frequency ratio; speed is a symmetric 100x slowdown/speedup range.
static constexpr float MaxPitchShiftSemitones = 48.0f;  // +/-4 octaves
static constexpr float MinSpeedFactor = 0.01f;          // 100x slowdown
static constexpr float MaxSpeedFactor = 100.0f;         // 100x speedup (mirror of MinSpeedFactor)

// Envelope below this fraction of the frame's peak envelope (-60 dB) counts as the floor, so quiet regions
// don't produce huge gain ratios. The gain itself is capped at +20 dB.
static constexpr float FormantEnvelopeFloorRatio = 1e-6f;
static constexpr float MaxFormantEnergyGain = 100.0f;
// Lower bound on the fundamental used for envelope smoothing; the 3-peak estimate can land near zero.
static constexpr float MinFormantBaseHz = 50.0f;

using namespace SpectralPitchShifterPrivate;

/** Read an envelope bin, mirroring about DC like ReadBin and clamping at Nyquist. */
static float ReadEnvelope(const float* Envelope, int32 NumBins, int32 Idx)
{
	if (Idx < 0)
	{
		Idx = -1 - Idx;
	}
	return Envelope[FMath::Min(Idx, NumBins - 1)];
}

/** Compares addresses as integers, so views into unrelated buffers compare safely. Empty views never overlap. */
static bool DoViewsOverlap(TArrayView<const float> A, TArrayView<const float> B)
{
	if (A.IsEmpty() || B.IsEmpty())
	{
		return false;
	}
	const UPTRINT AStart = reinterpret_cast<UPTRINT>(A.GetData());
	const UPTRINT BStart = reinterpret_cast<UPTRINT>(B.GetData());
	return AStart < BStart + B.Num() * sizeof(float) && BStart < AStart + A.Num() * sizeof(float);
}

/** Two down/up sweeps of a decaying running max, or with bTakeMin a growing running min.
 *  Running value carries across calls through InOutValue. */
template<bool bTakeMin>
static void SweepEnvelope(float* Envelope, int32 NumBins, float Decay, float& InOutValue)
{
	auto Apply = [Envelope, Decay, &InOutValue](int32 b)
	{
		const float Decayed = InOutValue * Decay;
		InOutValue = bTakeMin ? FMath::Min(Envelope[b], Decayed) : FMath::Max(Envelope[b], Decayed);
		Envelope[b] = InOutValue;
	};

	for (int32 Repeat = 0; Repeat < 2; ++Repeat)
	{
		for (int32 b = NumBins - 1; b >= 0; --b)
		{
			Apply(b);
		}
		for (int32 b = 0; b < NumBins; ++b)
		{
			Apply(b);
		}
	}
}

FSpectralPitchShifter::FSpectralPitchShifter(const FSettings& InSettings)
	: Settings(InSettings)
{
	check(Settings.WindowSize > 0 && FMath::IsPowerOfTwo(Settings.WindowSize));
	check(Settings.ZeroPadFactor >= 1 && FMath::IsPowerOfTwo(Settings.ZeroPadFactor));
	Settings.OverlapFactor = FMath::Max(4, Settings.OverlapFactor);
	check(Settings.OverlapFactor <= Settings.WindowSize);
	check(Settings.NumChannels > 0);
	check(Settings.SampleRate > 0.0f);

	const int32 FFTSize = Settings.WindowSize * Settings.ZeroPadFactor;
	HopSize = Settings.WindowSize / Settings.OverlapFactor;
	NumBins = FFTSize / 2;
	LongVerticalStep = GetLongVerticalStep(FFTSize, HopSize);
	LastInputAdvance = HopSize;  // Default: assume input advances by one hop initially
	TonalityLimitFreqNorm = 0.4f;

	STFT.Initialize(Settings.WindowSize, FFTSize, HopSize, Settings.NumChannels);

	// Allocate per-channel state
	ChannelStates.SetNum(Settings.NumChannels);
	for (FChannelState& Ch : ChannelStates)
	{
		Ch.PrevInputSpectrum.SetNumZeroed(NumBins * 2);
		Ch.PrevOutputSpectrum.SetNumZeroed(NumBins * 2);
		Ch.NewOutputSpectrum.SetNumZeroed(NumBins * 2);
	}

	// Allocate per-bin, per-channel prediction scratch (reused every frame)
	BinPredictions.SetNumZeroed(Settings.NumChannels * NumBins);

	// Allocate per-frame PrevInput rotation buffer (for time stretching)
	PrevInputRotationsVariable.SetNumZeroed(NumBins * 2);

	FormantEnvelope.SetNumZeroed(NumBins);

	// Precompute rotation tables
	ComputeTimeShiftRotations(CentreTimeRotations, NumBins, FFTSize,
		-static_cast<float>(Settings.WindowSize) * 0.5f);
	// PrevOutput rotation is fixed (output always advances by HopSize)
	ComputeTimeShiftRotations(PrevOutputRotations, NumBins, FFTSize,
		-static_cast<float>(HopSize));
}

FSpectralPitchShifter::~FSpectralPitchShifter() = default;

void FSpectralPitchShifter::Reset()
{
	STFT.Reset();
	SilenceFrameCount = 0;
	InputHopAccumulator = 0.0;
	LastInputAdvance = HopSize;
	FundamentalEstimateWeighted = 0.0f;
	FundamentalEstimateWeight = 0.0f;

	for (FChannelState& Ch : ChannelStates)
	{
		FMemory::Memzero(Ch.PrevInputSpectrum.GetData(), Ch.PrevInputSpectrum.Num() * sizeof(float));
		FMemory::Memzero(Ch.PrevOutputSpectrum.GetData(), Ch.PrevOutputSpectrum.Num() * sizeof(float));
	}
}

void FSpectralPitchShifter::SetPitchShift(float InSemitones)
{
	PitchShiftSemitones = FMath::Clamp(InSemitones, -MaxPitchShiftSemitones, MaxPitchShiftSemitones);
	PitchFactor = GetFrequencyMultiplier(PitchShiftSemitones);
}

void FSpectralPitchShifter::SetSpeed(float InSpeedFactor)
{
	SpeedFactor = FMath::Clamp(InSpeedFactor, MinSpeedFactor, MaxSpeedFactor);
}

void FSpectralPitchShifter::SetFormantMode(EFormantMode InFormantMode)
{
	FormantMode = InFormantMode;
}

void FSpectralPitchShifter::SetFormantBaseHz(float InFormantBaseHz)
{
	FormantBaseHz = InFormantBaseHz;
}

int32 FSpectralPitchShifter::GetInputFramesNeeded(int32 InNumOutputFrames) const
{
	const int64 MissingOutput = static_cast<int64>(InNumOutputFrames) - STFT.GetNumOutputFramesAvailable();
	if (MissingOutput <= 0)
	{
		return 0;
	}

	const int64 NumHops = (MissingOutput + HopSize - 1) / HopSize;
	// Only the hops BEFORE the final analysis require advancing input. Include
	// the fractional carry, already buffered samples, and any deferred skip.
	const double Advance = InputHopAccumulator + static_cast<double>(NumHops - 1) * HopSize * SpeedFactor;
	return STFT.GetInputFramesNeededForNextFrame(FMath::FloorToInt64(Advance));
}

int32 FSpectralPitchShifter::GetLatencyFrames() const
{
	return STFT.GetLatencyFrames();
}

double FSpectralPitchShifter::GetOutputSourcePosition() const
{
	return STFT.GetOutputSourcePosition();
}

FSpectralPitchShifter::FProcessResult FSpectralPitchShifter::Process(
	TArrayView<const float> InInterleavedAudio,
	TArrayView<float> OutInterleavedAudio)
{
	check(InInterleavedAudio.Num() % Settings.NumChannels == 0);
	check(OutInterleavedAudio.Num() % Settings.NumChannels == 0);
	checkf(!DoViewsOverlap(InInterleavedAudio, OutInterleavedAudio),
		TEXT("FSpectralPitchShifter::Process input and output must not overlap"));
	FProcessResult Result;
	const int32 MaxOutputFrames = OutInterleavedAudio.Num() / Settings.NumChannels;

	for (;;)
	{
		// Drain before synthesizing so even a large call is serviced using bounded
		// queues. If the caller's output is full, input may be only partly accepted.
		Result.NumOutputFramesProduced += STFT.PopOutput(
			OutInterleavedAudio.RightChop(Result.NumOutputFramesProduced * Settings.NumChannels),
			MaxOutputFrames - Result.NumOutputFramesProduced);
		Result.NumInputFramesConsumed += STFT.PushAudio(
			InInterleavedAudio.RightChop(Result.NumInputFramesConsumed * Settings.NumChannels));

		if (!STFT.HasNextFrame())
		{
			break;
		}
		ProcessFrame();
	}
	return Result;
}

float FSpectralPitchShifter::EstimateFundamentalBins()
{
	const FFundamentalPeakEstimate Peak = EstimateFundamentalPeak(FormantEnvelope);
	const float Weight = Peak.PeakEnergy;
	FundamentalEstimateWeighted += (static_cast<float>(Peak.Bins) * Weight - FundamentalEstimateWeighted) * 0.25f;
	FundamentalEstimateWeight += (Weight - FundamentalEstimateWeight) * 0.25f;
	return FundamentalEstimateWeighted / (FundamentalEstimateWeight + 1e-30f);
}

void FSpectralPitchShifter::ComputeFormantEnvelope()
{
	float* Envelope = FormantEnvelope.GetData();

	FMemory::Memzero(Envelope, NumBins * sizeof(float));
	for (int32 Ch = 0; Ch < Settings.NumChannels; ++Ch)
	{
		const float* Data = STFT.GetSpectrum(Ch).GetData();
		for (int32 b = 0; b < NumBins; ++b)
		{
			Envelope[b] += Data[2 * b] * Data[2 * b] + Data[2 * b + 1] * Data[2 * b + 1];
		}
	}

	const float BinHz = Settings.SampleRate / static_cast<float>(2 * NumBins);
	const float FundamentalBins = FMath::Max(FormantBaseHz > 0.0f ? FormantBaseHz / BinHz : EstimateFundamentalBins(), MinFormantBaseHz / BinHz);

	// Max sweeps bridge the gaps between harmonics; min sweeps pull the result back down onto the peaks.
	const float Decay = 1.0f - 1.0f / (0.5f * FundamentalBins + 1.0f);
	float Running = 0.0f;
	SweepEnvelope<false>(Envelope, NumBins, Decay, Running);
	SweepEnvelope<true>(Envelope, NumBins, 1.0f / Decay, Running);

	float PeakEnvelope = 0.0f;
	for (int32 b = 0; b < NumBins; ++b)
	{
		PeakEnvelope = FMath::Max(PeakEnvelope, Envelope[b]);
	}
	FormantEnvelopeFloor = PeakEnvelope * FormantEnvelopeFloorRatio + NoiseFloorEnergy;
}

float FSpectralPitchShifter::GetFormantGain(float OutputBin, float InputBin) const
{
	const float* Envelope = FormantEnvelope.GetData();
	auto SampleEnvelope = [Envelope, this](float Index) -> float
	{
		const int32 IndexFloor = FMath::FloorToInt32(Index);
		const float Frac = Index - static_cast<float>(IndexFloor);
		const float Low = ReadEnvelope(Envelope, NumBins, IndexFloor);
		const float High = ReadEnvelope(Envelope, NumBins, IndexFloor + 1);
		return Low + (High - Low) * Frac;
	};

	const float Target = SampleEnvelope(OutputBin) + FormantEnvelopeFloor;
	const float Source = SampleEnvelope(InputBin) + FormantEnvelopeFloor;
	return FMath::Min(Target / Source, MaxFormantEnergyGain);
}

void FSpectralPitchShifter::ProcessFrame()
{
	// Silence bypass
	{
		float TotalEnergy = 0.0f;
		for (int32 Ch = 0; Ch < Settings.NumChannels; ++Ch)
		{
			TArrayView<float> Spectrum = STFT.GetSpectrum(Ch);
			const float* Data = Spectrum.GetData();
			for (int32 b = 0; b < NumBins; ++b)
			{
				TotalEnergy += Data[2 * b] * Data[2 * b] + Data[2 * b + 1] * Data[2 * b + 1];
			}
		}

		if (TotalEnergy < NoiseFloorEnergy)
		{
			++SilenceFrameCount;
		}
		else
		{
			SilenceFrameCount = 0;
		}

		if (SilenceFrameCount >= SilenceFrameThreshold)
		{
			// Still need to compute input advance for silence frames
			const double InputHopFloat = static_cast<double>(HopSize) * SpeedFactor;
			InputHopAccumulator += InputHopFloat;
			const int32 SilenceAdvance = FMath::FloorToInt32(InputHopAccumulator);
			InputHopAccumulator -= SilenceAdvance;

			for (int32 Ch = 0; Ch < Settings.NumChannels; ++Ch)
			{
				TArrayView<float> Spectrum = STFT.GetSpectrum(Ch);
				FMemory::Memzero(Spectrum.GetData(), Spectrum.Num() * sizeof(float));
				FChannelState& State = ChannelStates[Ch];
				FMemory::Memzero(State.PrevInputSpectrum.GetData(), State.PrevInputSpectrum.Num() * sizeof(float));
				FMemory::Memzero(State.PrevOutputSpectrum.GetData(), State.PrevOutputSpectrum.Num() * sizeof(float));
			}
			FundamentalEstimateWeighted = 0.0f;
			FundamentalEstimateWeight = 0.0f;
			LastInputAdvance = SilenceAdvance;
			STFT.SynthesizeFrame(SilenceAdvance);
			return;
		}
	}

	// Compute input advance for this frame
	const double InputHopFloat = static_cast<double>(HopSize) * SpeedFactor;
	InputHopAccumulator += InputHopFloat;
	const int32 InputAdvanceFrames = FMath::FloorToInt32(InputHopAccumulator);
	InputHopAccumulator -= InputAdvanceFrames;

	const float FreqFactor = PitchFactor;
	const float TimeFactor = 1.0f / SpeedFactor;
	const float HorizontalTimeFactor = LastInputAdvance > 0 ? static_cast<float>(HopSize) / LastInputAdvance : 0.0f;
	const float FFTSizeF = static_cast<float>(NumBins * 2);
	const int32 FFTSize = NumBins * 2;
	const int32 NumChannels = Settings.NumChannels;

	const bool bApplyFormants = FormantMode == EFormantMode::Smoothed && !FMath::IsNearlyEqual(PitchFactor, 1.0f);
	if (bApplyFormants)
	{
		ComputeFormantEnvelope();
	}

	// Compute per-frame PrevInput rotations based on PREVIOUS frame's actual input advance
	ComputeTimeShiftRotations(PrevInputRotationsVariable, NumBins, FFTSize,
		-static_cast<float>(LastInputAdvance));
	const float* PrevInputRotations = PrevInputRotationsVariable.GetData();

	// Per-channel setup and Pass 1 (time prediction).
	// Must complete for ALL channels before Pass 2 (cross-channel).
	for (int32 Ch = 0; Ch < NumChannels; ++Ch)
	{
		TArrayView<float> Spectrum = STFT.GetSpectrum(Ch);
		FChannelState& State = ChannelStates[Ch];

		float* CurrentBands = Spectrum.GetData();
		float* PrevInput = State.PrevInputSpectrum.GetData();
		float* PrevOutput = State.PrevOutputSpectrum.GetData();
		float* NewOutput = State.NewOutputSpectrum.GetData();
		FBinPrediction* ChPredictions = BinPredictions.GetData() + Ch * NumBins;

		// Centre-time rotation on the current input spectrum
		for (int32 b = 0; b < NumBins; ++b)
		{
			float R, I;
			ComplexMultiply(
				CurrentBands[2 * b], CurrentBands[2 * b + 1],
				CentreTimeRotations[2 * b], CentreTimeRotations[2 * b + 1],
				R, I);
			CurrentBands[2 * b] = R;
			CurrentBands[2 * b + 1] = I;
		}

		// Rotate the previous spectra back in time
		for (int32 b = 0; b < NumBins; ++b)
		{
			float R, I;
			ComplexMultiply(
				PrevInput[2 * b], PrevInput[2 * b + 1],
				PrevInputRotations[2 * b], PrevInputRotations[2 * b + 1],
				R, I);
			PrevInput[2 * b] = R;
			PrevInput[2 * b + 1] = I;

			ComplexMultiply(
				PrevOutput[2 * b], PrevOutput[2 * b + 1],
				PrevOutputRotations[2 * b], PrevOutputRotations[2 * b + 1],
				R, I);
			PrevOutput[2 * b] = R;
			PrevOutput[2 * b + 1] = I;
		}

		// Pass 1: Time (horizontal) prediction — fills ALL output bins
		for (int32 b = 0; b < NumBins; ++b)
		{
			const float BinF = static_cast<float>(b);
			const float OutFreq = (BinF + 0.5f) / FFTSizeF;
			float InputBin;
			float FreqGrad;

			if (OutFreq > TonalityLimitFreqNorm * FreqFactor)
			{
				const float InFreq = OutFreq - (FreqFactor - 1.0f) * TonalityLimitFreqNorm;
				InputBin = InFreq * FFTSizeF - 0.5f;
				FreqGrad = 1.0f;
			}
			else
			{
				InputBin = (BinF + 0.5f) / FreqFactor - 0.5f;
				FreqGrad = 1.0f / FreqFactor;
			}

			if (InputBin >= static_cast<float>(NumBins) || InputBin < static_cast<float>(-NumBins))
			{
				NewOutput[2 * b] = 0.0f;
				NewOutput[2 * b + 1] = 0.0f;
				ChPredictions[b] = { InputBin, 0.0f, 0.0f, 0.0f };
				continue;
			}

			float Energy = GetEnergy(CurrentBands, NumBins, InputBin);
			Energy *= FMath::Max(0.0f, FreqGrad);
			if (bApplyFormants)
			{
				Energy *= GetFormantGain(BinF, InputBin);
			}

			float BinR, BinI;
			GetBin(CurrentBands, NumBins, InputBin, BinR, BinI);

			ChPredictions[b] = { InputBin, Energy, BinR, BinI };

			float PrevBinR, PrevBinI;
			GetBin(PrevInput, NumBins, InputBin, PrevBinR, PrevBinI);

			float FreqTwistR, FreqTwistI;
			ComplexMultiplyConj(BinR, BinI, PrevBinR, PrevBinI, FreqTwistR, FreqTwistI);

			float ScaledR, ScaledI;
			ScaleAngle(FreqTwistR, FreqTwistI, HorizontalTimeFactor / FreqGrad, ScaledR, ScaledI);

			float TimePredR, TimePredI;
			ComplexMultiply(PrevOutput[2 * b], PrevOutput[2 * b + 1],
				ScaledR, ScaledI, TimePredR, TimePredI);

			const float PrevEnergy = GetEnergy(PrevInput, NumBins, InputBin);
			const float CurEnergy = BinR * BinR + BinI * BinI;
			const float Norm = FMath::Max(PrevEnergy, CurEnergy) + PredictionNoiseFloor;

			NewOutput[2 * b] = TimePredR / Norm;
			NewOutput[2 * b + 1] = TimePredI / Norm;
		}

		// Save current input as previous (before Pass 2 modifies anything)
		FMemory::Memcpy(PrevInput, CurrentBands, NumBins * 2 * sizeof(float));
	}

	// Pass 2: Vertical refinement with cross-channel leader pattern
	//
	// For each bin: find the channel with max energy, do full vertical
	// prediction for that channel, then phase-lock other channels to the
	// leader via the input phase difference.
	for (int32 b = 0; b < NumBins; ++b)
	{
		// Find max-energy channel for this bin
		int32 LeaderCh = 0;
		float LeaderEnergy = BinPredictions[0 * NumBins + b].Energy;
		for (int32 Ch = 1; Ch < NumChannels; ++Ch)
		{
			const float ChEnergy = BinPredictions[Ch * NumBins + b].Energy;
			if (ChEnergy > LeaderEnergy)
			{
				LeaderCh = Ch;
				LeaderEnergy = ChEnergy;
			}
		}

		if (LeaderEnergy <= 0.0f)
		{
			continue; // all channels silent at this bin
		}

		// Vertical prediction for the leader channel
		const FBinPrediction& LeaderPred = BinPredictions[LeaderCh * NumBins + b];
		float* LeaderOutput = ChannelStates[LeaderCh].NewOutputSpectrum.GetData();
		const float* LeaderInput = STFT.GetSpectrum(LeaderCh).GetData();

		float PhaseR = LeaderOutput[2 * b];
		float PhaseI = LeaderOutput[2 * b + 1];

		const int32 VerticalSteps[] = { 1, LongVerticalStep };
		for (int32 Step : VerticalSteps)
		{
			if (b >= Step)
			{
				float DownBinR, DownBinI;
				GetBin(LeaderInput, NumBins, LeaderPred.InputBin - TimeFactor * static_cast<float>(Step),
					DownBinR, DownBinI);

				float TwistR, TwistI;
				ComplexMultiplyConj(LeaderPred.InputR, LeaderPred.InputI, DownBinR, DownBinI, TwistR, TwistI);

				float PredR, PredI;
				ComplexMultiply(LeaderOutput[2 * (b - Step)], LeaderOutput[2 * (b - Step) + 1],
					TwistR, TwistI, PredR, PredI);

				PhaseR += PredR;
				PhaseI += PredI;
			}

			if (b + Step < NumBins)
			{
				// Use the upper bin's mapped input position, then predict DOWN from it.
				// The inverse twist is essential: multiplying by the forward twist
				// doubles the relative phase error, even for identity processing.
				const FBinPrediction& UpPred = BinPredictions[LeaderCh * NumBins + b + Step];
				float DownBinR, DownBinI;
				GetBin(LeaderInput, NumBins, UpPred.InputBin - TimeFactor * static_cast<float>(Step),
					DownBinR, DownBinI);

				float TwistR, TwistI;
				ComplexMultiplyConj(UpPred.InputR, UpPred.InputI, DownBinR, DownBinI, TwistR, TwistI);

				float PredR, PredI;
				ComplexMultiplyConj(LeaderOutput[2 * (b + Step)], LeaderOutput[2 * (b + Step) + 1],
					TwistR, TwistI, PredR, PredI);

				PhaseR += PredR;
				PhaseI += PredI;
			}
		}

		// Generate leader channel output
		GenerateComplex(LeaderPred.Energy, PhaseR, PhaseI, LeaderPred.InputR, LeaderPred.InputI,
			LeaderOutput[2 * b], LeaderOutput[2 * b + 1]);

		// Phase-lock other channels to the leader
		for (int32 Ch = 0; Ch < NumChannels; ++Ch)
		{
			if (Ch == LeaderCh)
			{
				continue;
			}

			const FBinPrediction& ChPred = BinPredictions[Ch * NumBins + b];
			if (ChPred.Energy <= 0.0f)
			{
				continue;
			}

			float* ChOutput = ChannelStates[Ch].NewOutputSpectrum.GetData();

			// Phase difference between this channel's input and the leader's input
			float ChannelTwistR, ChannelTwistI;
			ComplexMultiplyConj(ChPred.InputR, ChPred.InputI,
				LeaderPred.InputR, LeaderPred.InputI, ChannelTwistR, ChannelTwistI);

			// Apply the leader's output phase with channel twist
			float ChannelPhaseR, ChannelPhaseI;
			ComplexMultiply(LeaderOutput[2 * b], LeaderOutput[2 * b + 1],
				ChannelTwistR, ChannelTwistI, ChannelPhaseR, ChannelPhaseI);

			GenerateComplex(ChPred.Energy, ChannelPhaseR, ChannelPhaseI,
				ChPred.InputR, ChPred.InputI,
				ChOutput[2 * b], ChOutput[2 * b + 1]);
		}
	}

	// Update previous output and write back to the STFT spectra
	for (int32 Ch = 0; Ch < NumChannels; ++Ch)
	{
		TArrayView<float> Spectrum = STFT.GetSpectrum(Ch);
		FChannelState& State = ChannelStates[Ch];

		float* CurrentBands = Spectrum.GetData();
		float* PrevOutput = State.PrevOutputSpectrum.GetData();
		float* NewOutput = State.NewOutputSpectrum.GetData();

		for (int32 b = 0; b < NumBins; ++b)
		{
			PrevOutput[2 * b] = NewOutput[2 * b];
			PrevOutput[2 * b + 1] = NewOutput[2 * b + 1];

			float R, I;
			ComplexMultiply(
				NewOutput[2 * b], NewOutput[2 * b + 1],
				CentreTimeRotations[2 * b], -CentreTimeRotations[2 * b + 1],
				R, I);
			CurrentBands[2 * b] = R;
			CurrentBands[2 * b + 1] = I;
		}
	}

	LastInputAdvance = InputAdvanceFrames;
	STFT.SynthesizeFrame(InputAdvanceFrames);
}

} // namespace Audio
