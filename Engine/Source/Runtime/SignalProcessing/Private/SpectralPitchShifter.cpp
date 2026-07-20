// Copyright Epic Games, Inc. All Rights Reserved.

#include "DSP/SpectralPitchShifter.h"
#include "DSP/Dsp.h"

namespace Audio
{

// Pitch/speed envelope. Values passed to the setters are clamped (not rejected) to these
// bounds. Pitch is clamped in semitones (its caller-facing unit) then converted to a
// frequency ratio; speed is a symmetric 100x slowdown/speedup range.
static constexpr float MaxPitchShiftSemitones = 48.0f;  // +/-4 octaves
static constexpr float MinSpeedFactor = 0.01f;          // 100x slowdown
static constexpr float MaxSpeedFactor = 100.0f;         // 100x speedup (mirror of MinSpeedFactor)

// =============================================================================
// Complex number helpers (interleaved Re/Im pairs)
// =============================================================================

static FORCEINLINE void ComplexMultiply(
	float AR, float AI, float BR, float BI,
	float& OutR, float& OutI)
{
	OutR = AR * BR - AI * BI;
	OutI = AR * BI + AI * BR;
}

static FORCEINLINE void ComplexMultiplyConj(
	float AR, float AI, float BR, float BI,
	float& OutR, float& OutI)
{
	// A * conj(B) = (AR*BR + AI*BI) + i(AI*BR - AR*BI)
	OutR = AR * BR + AI * BI;
	OutI = AI * BR - AR * BI;
}

/** Read a single complex bin from a modified-FFT spectrum.
 *  Modified FFT bins are at freq (b+0.5)/FFTSize, so the conjugate symmetry
 *  for negative indices is: X[-(b+0.5)] = conj(X[b+0.5]), i.e. index -1 maps
 *  to conj(bin 0), index -2 maps to conj(bin 1), etc. */
static void ReadBin(
	const float* Spectrum, int32 NumBins, int32 Idx,
	float& R, float& I)
{
	if (Idx >= 0 && Idx < NumBins)
	{
		R = Spectrum[2 * Idx];
		I = Spectrum[2 * Idx + 1];
	}
	else if (Idx < 0 && (-1 - Idx) < NumBins)
	{
		const int32 MirrorIdx = -1 - Idx;
		R = Spectrum[2 * MirrorIdx];
		I = -Spectrum[2 * MirrorIdx + 1];
	}
	else
	{
		R = 0.0f;
		I = 0.0f;
	}
}

/** Interpolate a complex bin from a spectrum at a fractional index. */
static void GetBin(
	const float* Spectrum, int32 NumBins,
	float Index,
	float& OutR, float& OutI)
{
	const int32 IndexFloor = FMath::FloorToInt32(Index);
	const float Frac = Index - static_cast<float>(IndexFloor);

	float LowR, LowI, HighR, HighI;
	ReadBin(Spectrum, NumBins, IndexFloor, LowR, LowI);
	ReadBin(Spectrum, NumBins, IndexFloor + 1, HighR, HighI);

	OutR = LowR + (HighR - LowR) * Frac;
	OutI = LowI + (HighI - LowI) * Frac;
}

/** Get energy (magnitude squared) at a fractional bin index, interpolated. */
static float GetEnergy(const float* Spectrum, int32 NumBins, float Index)
{
	const int32 IndexFloor = FMath::FloorToInt32(Index);
	const float Frac = Index - static_cast<float>(IndexFloor);

	auto ReadEnergyAtBin = [Spectrum, NumBins](int32 Idx) -> float
	{
		float R, I;
		ReadBin(Spectrum, NumBins, Idx, R, I);
		return R * R + I * I;
	};

	const float LowE = ReadEnergyAtBin(IndexFloor);
	const float HighE = ReadEnergyAtBin(IndexFloor + 1);
	return LowE + (HighE - LowE) * Frac;
}

/** Build a complex value with the given energy along a phase direction.
 *  Normalizes the phase vector to unit length, then scales by sqrt(energy).
 *  If the phase direction is degenerate (zero length), falls back to the
 *  supplied input phase. */
static void GenerateComplex(
	float Energy,
	float PhaseR, float PhaseI,
	float FallbackR, float FallbackI,
	float& OutR, float& OutI)
{
	float PhaseNorm = PhaseR * PhaseR + PhaseI * PhaseI;
	if (PhaseNorm <= 0.0f)
	{
		PhaseR = FallbackR;
		PhaseI = FallbackI;
		PhaseNorm = PhaseR * PhaseR + PhaseI * PhaseI;
	}

	if (PhaseNorm > 0.0f)
	{
		const float Scale = FMath::Sqrt(Energy / PhaseNorm);
		OutR = PhaseR * Scale;
		OutI = PhaseI * Scale;
	}
	else
	{
		OutR = 0.0f;
		OutI = 0.0f;
	}
}

/** Scale the angle of a complex rotation by a multiplier. */
static void ScaleAngle(
	float InR, float InI, float Multiplier,
	float& OutR, float& OutI)
{
	const float Mag = FMath::Sqrt(InR * InR + InI * InI);
	const float Phase = FMath::Atan2(InI, InR) * Multiplier;
	OutR = Mag * FMath::Cos(Phase);
	OutI = Mag * FMath::Sin(Phase);
}

/** Precompute time-shift rotation table. */
static void ComputeTimeShiftRotations(
	TArray<float>& OutRotations, int32 NumBins, int32 FFTSize, float ShiftSamples)
{
	OutRotations.SetNumUninitialized(NumBins * 2);
	for (int32 b = 0; b < NumBins; ++b)
	{
		const float Phase = -UE_TWO_PI * (static_cast<float>(b) + 0.5f) * ShiftSamples / static_cast<float>(FFTSize);
		OutRotations[2 * b]     = FMath::Cos(Phase);
		OutRotations[2 * b + 1] = FMath::Sin(Phase);
	}
}

// =============================================================================
// FSpectralPitchShifter implementation
// =============================================================================

FSpectralPitchShifter::FSpectralPitchShifter(const FSettings& InSettings)
	: Settings(InSettings)
{
	check(Settings.WindowSize > 0 && FMath::IsPowerOfTwo(Settings.WindowSize));
	check(Settings.ZeroPadFactor >= 1 && FMath::IsPowerOfTwo(Settings.ZeroPadFactor));
	check(Settings.OverlapFactor >= 4 && Settings.OverlapFactor <= Settings.WindowSize);
	check(Settings.NumChannels > 0);
	check(Settings.SampleRate > 0.0f);

	const int32 FFTSize = Settings.WindowSize * Settings.ZeroPadFactor;
	HopSize = Settings.WindowSize / Settings.OverlapFactor;
	NumBins = FFTSize / 2;
	LongVerticalStep = Settings.WindowSize / HopSize;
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
	InputHopAccumulator = 0.0f;
	LastInputAdvance = HopSize;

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

int32 FSpectralPitchShifter::GetInputFramesNeeded(int32 InNumOutputFrames) const
{
	return FMath::CeilToInt32(static_cast<float>(InNumOutputFrames) * SpeedFactor);
}

int32 FSpectralPitchShifter::GetLatencyFrames() const
{
	return STFT.GetLatencyFrames();
}

int32 FSpectralPitchShifter::Process(
	TArrayView<const float> InInterleavedAudio,
	TArrayView<float> OutInterleavedAudio)
{
	STFT.PushAudio(InInterleavedAudio);

	while (STFT.HasNextFrame())
	{
		ProcessFrame();
	}

	const int32 MaxOutputFrames = OutInterleavedAudio.Num() / Settings.NumChannels;
	return STFT.PopOutput(OutInterleavedAudio, MaxOutputFrames);
}

void FSpectralPitchShifter::ProcessFrame()
{
	// --- Silence bypass ---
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
			const float InputHopFloat = static_cast<float>(HopSize) * SpeedFactor;
			InputHopAccumulator += InputHopFloat;
			const int32 SilenceAdvance = FMath::FloorToInt32(InputHopAccumulator);
			InputHopAccumulator -= static_cast<float>(SilenceAdvance);

			for (int32 Ch = 0; Ch < Settings.NumChannels; ++Ch)
			{
				TArrayView<float> Spectrum = STFT.GetSpectrum(Ch);
				FMemory::Memzero(Spectrum.GetData(), Spectrum.Num() * sizeof(float));
				FChannelState& State = ChannelStates[Ch];
				FMemory::Memzero(State.PrevInputSpectrum.GetData(), State.PrevInputSpectrum.Num() * sizeof(float));
				FMemory::Memzero(State.PrevOutputSpectrum.GetData(), State.PrevOutputSpectrum.Num() * sizeof(float));
			}
			LastInputAdvance = SilenceAdvance;
			STFT.SynthesizeFrame(SilenceAdvance);
			return;
		}
	}

	// --- Compute input advance for this frame ---
	const float InputHopFloat = static_cast<float>(HopSize) * SpeedFactor;
	InputHopAccumulator += InputHopFloat;
	const int32 InputAdvanceFrames = FMath::FloorToInt32(InputHopAccumulator);
	InputHopAccumulator -= static_cast<float>(InputAdvanceFrames);

	const float FreqFactor = PitchFactor;
	const float TimeFactor = 1.0f / FMath::Max(SpeedFactor, 0.01f);
	const float FFTSizeF = static_cast<float>(NumBins * 2);
	const int32 FFTSize = NumBins * 2;
	const int32 NumChannels = Settings.NumChannels;

	// Compute per-frame PrevInput rotations based on PREVIOUS frame's actual input advance
	ComputeTimeShiftRotations(PrevInputRotationsVariable, NumBins, FFTSize,
		-static_cast<float>(LastInputAdvance));
	const float* PrevInputRotations = PrevInputRotationsVariable.GetData();

	// =====================================================================
	// Per-channel setup and Pass 1 (time prediction).
	// Must complete for ALL channels before Pass 2 (cross-channel).
	// =====================================================================
	for (int32 Ch = 0; Ch < NumChannels; ++Ch)
	{
		TArrayView<float> Spectrum = STFT.GetSpectrum(Ch);
		FChannelState& State = ChannelStates[Ch];

		float* CurrentBands = Spectrum.GetData();
		float* PrevInput = State.PrevInputSpectrum.GetData();
		float* PrevOutput = State.PrevOutputSpectrum.GetData();
		float* NewOutput = State.NewOutputSpectrum.GetData();
		FBinPrediction* ChPredictions = BinPredictions.GetData() + Ch * NumBins;

		// --- Centre-time rotation on the current input spectrum ---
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

		// --- Rotate the previous spectra back in time ---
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

		// --- Pass 1: Time (horizontal) prediction — fills ALL output bins ---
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

			float BinR, BinI;
			GetBin(CurrentBands, NumBins, InputBin, BinR, BinI);

			ChPredictions[b] = { InputBin, Energy, BinR, BinI };

			float PrevBinR, PrevBinI;
			GetBin(PrevInput, NumBins, InputBin, PrevBinR, PrevBinI);

			float FreqTwistR, FreqTwistI;
			ComplexMultiplyConj(BinR, BinI, PrevBinR, PrevBinI, FreqTwistR, FreqTwistI);

			float ScaledR, ScaledI;
			ScaleAngle(FreqTwistR, FreqTwistI, TimeFactor * FreqFactor, ScaledR, ScaledI);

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

	// =====================================================================
	// Pass 2: Vertical refinement with cross-channel leader pattern
	//
	// For each bin: find the channel with max energy, do full vertical
	// prediction for that channel, then phase-lock other channels to the
	// leader via the input phase difference.
	// =====================================================================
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

		// --- Vertical prediction for the leader channel ---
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
				float UpBinR, UpBinI;
				GetBin(LeaderInput, NumBins, LeaderPred.InputBin + TimeFactor * static_cast<float>(Step),
					UpBinR, UpBinI);

				float TwistR, TwistI;
				ComplexMultiplyConj(UpBinR, UpBinI, LeaderPred.InputR, LeaderPred.InputI, TwistR, TwistI);

				float PredR, PredI;
				ComplexMultiply(LeaderOutput[2 * (b + Step)], LeaderOutput[2 * (b + Step) + 1],
					TwistR, TwistI, PredR, PredI);

				PhaseR += PredR;
				PhaseI += PredI;
			}
		}

		// Generate leader channel output
		GenerateComplex(LeaderPred.Energy, PhaseR, PhaseI, LeaderPred.InputR, LeaderPred.InputI,
			LeaderOutput[2 * b], LeaderOutput[2 * b + 1]);

		// --- Phase-lock other channels to the leader ---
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

	// --- Update previous output and write back to the STFT spectra ---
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
