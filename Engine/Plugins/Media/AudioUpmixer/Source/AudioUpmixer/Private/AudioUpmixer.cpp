// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AudioUpmixer.h"
#include "SteeringTables.h"
#include "UpmixedAudioSample.h"

#include "DSP/AlignedBuffer.h"
#include "DSP/FFTAlgorithm.h"
#include "Modules/ModuleManager.h"

namespace AudioUpmixer
{
	/** One complex bin. The engine FFT stores spectra as interleaved real/imaginary floats. */
	struct FBin
	{
		float r;
		float i;
	};

	/** STFT size in frames. Must be even. */
	constexpr int32 FFTSize = 4096;

	/** Distance between STFT frames. With sqrt-Hann windows a quarter of the FFT size gives constant overlap-add. */
	constexpr int32 HopSize = FFTSize / 4;

	/** Number of unique bins of the real FFT. */
	constexpr int32 NumBins = FFTSize / 2 + 1;

	/** Zeros that are prepended to the stream, so that the first output frame is covered by all overlapping STFT frames. */
	constexpr int32 PreRoll = FFTSize - HopSize;

	constexpr int32 MaxOutputChannels = 8;

	/** Output channel indices (media framework order). */
	enum EOutputChannel
	{
		FrontLeft = 0,
		FrontRight,
		Center,
		Lfe,
		SideLeft,
		SideRight,
		BackLeft,
		BackRight,
	};

	/** Per-frame one pole smoothing coefficient (1 = no smoothing) of the steering gains of each bin. */
	constexpr float SteeringSmoothing = 0.8f;

	/** Largest accepted packet in frames, which keeps all buffer sizes and offsets well inside 32 bits. */
	constexpr uint32 MaxPacketFrames = 1 << 16;

	/** Largest magnitude of an input sample. Larger values are no audio and would overflow the power computation. */
	constexpr float MaxInputMagnitude = 1.0e6f;

	constexpr float Epsilon = 1.0e-20f;

	/**
	 * An input channel whose magnitude in a bin is below this share of the louder channel (-60 dB) has no meaningful phase.
	 * Its outputs then take the phase of the louder channel.
	 */
	constexpr float WeakChannelRatio = 0.001f;
}

DEFINE_LOG_CATEGORY_STATIC(LogAudioUpmixer, Log, All);

class FAudioUpmixer::FImpl
{
public:
	bool Configure(const FAudioUpmixConfig& InConfig)
	{
		if (HasPendingData()
			|| (InConfig.Layout != EAudioUpmixLayout::Surround_5_1 && InConfig.Layout != EAudioUpmixLayout::Surround_7_1)
			|| !FMath::IsFinite(InConfig.LfeLowEndHz) || !FMath::IsFinite(InConfig.LfeUpperEndHz)
			|| !(InConfig.LfeLowEndHz >= 0.0f) || !(InConfig.LfeUpperEndHz > InConfig.LfeLowEndHz)
			|| !(InConfig.OutputGainDb >= -120.0f && InConfig.OutputGainDb <= 60.0f)
			|| !(InConfig.SurroundGainDb >= -120.0f && InConfig.SurroundGainDb <= 60.0f)
			|| !(InConfig.LfeGainDb >= -120.0f && InConfig.LfeGainDb <= 60.0f))
		{
			return false;
		}
		if (!FFT.IsValid() && !InitializeDsp())
		{
			return false;
		}

		Config = InConfig;
		UpdateOutputGain();
		ResetState();
		bConfigured = true;
		return true;
	}

	const FAudioUpmixConfig& GetConfig() const
	{
		return Config;
	}

	bool ProcessInput(const TSharedRef<IMediaAudioSample, ESPMode::ThreadSafe>& Sample)
	{
		if (!bConfigured || bDraining || Sample->GetFormat() != EMediaAudioSampleFormat::Float || Sample->GetChannels() != 2)
		{
			return false;
		}

		const uint32 Rate = Sample->GetSampleRate();
		if (Rate == 0 || (SampleRate != 0 && Rate != SampleRate))
		{
			return false;
		}

		const uint32 NumFrames = Sample->GetFrames();
		if (NumFrames == 0)
		{
			return false;
		}
		const float* Data = static_cast<const float*>(Sample->GetBuffer());
		if (NumFrames > AudioUpmixer::MaxPacketFrames || Data == nullptr)
		{
			return false;
		}

		if (SampleRate == 0)
		{
			SampleRate = Rate;
			BuildLfeWeights();
		}

		FPacketInfo& Info = Pending.AddDefaulted_GetRef();
		Info.NumFrames = NumFrames;
		Info.Duration = Sample->GetDuration();
		Info.Time = Sample->GetTime();
		Info.Timecode = Sample->GetTimecode();
		Info.OutputProtection = Sample->GetOutputProtection();

		const int32 Offset = InputL.AddUninitialized(NumFrames);
		InputR.AddUninitialized(NumFrames);
		for (uint32 i = 0; i < NumFrames; ++i)
		{
			InputL[Offset + i] = Sanitize(Data[2 * i]);
			InputR[Offset + i] = Sanitize(Data[2 * i + 1]);
		}

		RunFrames();
		EmitReadyPackets();
		return true;
	}

	bool IsOutputAvailable() const
	{
		return OutputQueue.Num() > 0;
	}

	TSharedPtr<IMediaAudioSample, ESPMode::ThreadSafe> GetOutput()
	{
		if (OutputQueue.IsEmpty())
		{
			return nullptr;
		}
		TSharedRef<IMediaAudioSample, ESPMode::ThreadSafe> Output = OutputQueue[0];
		OutputQueue.RemoveAt(0);
		return Output;
	}

	TSharedPtr<IMediaAudioSample, ESPMode::ThreadSafe> Flush(bool bFadeOut)
	{
		if (!bConfigured)
		{
			return nullptr;
		}

		if (!bDraining)
		{
			bDraining = true;
			if (SampleRate != 0)
			{
				// Push the stream through the STFT with one window of silence, so that all pending frames are complete.
				InputL.AddZeroed(AudioUpmixer::FFTSize);
				InputR.AddZeroed(AudioUpmixer::FFTSize);
				RunFrames();
				EmitReadyPackets();
			}

			if (bFadeOut)
			{
				// All frames that are still to be returned form one linear ramp down to zero.
				uint64 TotalFrames = 0;
				for (const TSharedRef<FUpmixedAudioSample, ESPMode::ThreadSafe>& Sample : OutputQueue)
				{
					TotalFrames += Sample->GetFrames();
				}
				uint64 FirstFrame = 0;
				for (const TSharedRef<FUpmixedAudioSample, ESPMode::ThreadSafe>& Sample : OutputQueue)
				{
					Sample->ApplyFadeOut(FirstFrame, TotalFrames);
					FirstFrame += Sample->GetFrames();
				}
			}
		}

		if (TSharedPtr<IMediaAudioSample, ESPMode::ThreadSafe> Output = GetOutput())
		{
			return Output;
		}

		ResetState();
		return nullptr;
	}

	void Reset()
	{
		if (bConfigured)
		{
			ResetState();
		}
	}

private:
	/** Metadata of an input packet, which is passed on to the output packet at the same position. */
	struct FPacketInfo
	{
		uint32 NumFrames = 0;
		FTimespan Duration;
		FMediaTimeStamp Time;
		TOptional<FTimecode> Timecode;
		EMediaAudioSampleOutputProtection OutputProtection = EMediaAudioSampleOutputProtection::None;
	};

	/**
	 * Angle in degrees (0 to 180) of the complex number (Re, Im), taken from the upper half plane: |atan2(Im, Re)|.
	 * The arctangent of the ratio is a polynomial fitted to the range 0 to 1 (maximum error 1e-4 degrees), which is
	 * several times cheaper than the library function.
	 */
	static float AbsAngleDegrees(float Re, float AbsIm)
	{
		const float AbsRe = FMath::Abs(Re);
		const float Larger = FMath::Max(AbsRe, AbsIm);
		if (Larger <= 0.0f)
		{
			return 0.0f;
		}
		const float T = FMath::Min(AbsRe, AbsIm) / Larger;
		const float T2 = T * T;
		float Angle = T * (0.999977219f + T2 * (-0.332622828f + T2 * (0.193540377f + T2 * (-0.116426481f + T2 * (0.0526473492f + T2 * -0.0117191344f)))));
		Angle = AbsIm > AbsRe ? UE_HALF_PI - Angle : Angle;
		Angle = Re < 0.0f ? UE_PI - Angle : Angle;
		return Angle * (180.0f / UE_PI);
	}

	/**
	 * Creates the FFT and everything that depends on it. This is done by the first Configure() instead of the constructor,
	 * so that a missing FFT implementation can be reported to the caller. Leaves the instance unconfigured on failure.
	 */
	bool InitializeDsp()
	{
		// The FFT algorithms are registered when the SignalProcessing module starts, which nothing else may have caused yet.
		if (FModuleManager::Get().LoadModule("SignalProcessing") == nullptr)
		{
			UE_LOGF(LogAudioUpmixer, Warning, "The SignalProcessing module could not be loaded.");
			return false;
		}

		Audio::FFFTSettings FFTSettings;
		FFTSettings.Log2Size = FMath::FloorLog2(AudioUpmixer::FFTSize);
		FFTSettings.bArrays128BitAligned = true;
		FFTSettings.bEnableHardwareAcceleration = true;
		FFT = Audio::FFFTFactory::NewFFTAlgorithm(FFTSettings);
		if (!FFT.IsValid())
		{
			UE_LOGF(LogAudioUpmixer, Warning, "No FFT algorithm supports a real FFT of %d points with 128 bit aligned buffers.", AudioUpmixer::FFTSize);
			return false;
		}
		if (FFT->NumInputFloats() != AudioUpmixer::FFTSize || FFT->NumOutputFloats() < 2 * AudioUpmixer::NumBins)
		{
			UE_LOGF(LogAudioUpmixer, Warning, "The FFT algorithm has an unexpected buffer layout (%d input, %d output floats).",
				FFT->NumInputFloats(), FFT->NumOutputFloats());
			FFT.Reset();
			return false;
		}

		TimeBuffer.SetNumZeroed(FFT->NumInputFloats());
		SpectrumL.SetNumZeroed(FFT->NumOutputFloats());
		SpectrumR.SetNumZeroed(FFT->NumOutputFloats());
		for (Audio::FAlignedFloatBuffer& Spectrum : OutSpectra)
		{
			Spectrum.SetNumZeroed(FFT->NumOutputFloats());
		}

		// The scaling of the FFT depends on the implementation, so measure the gain of a forward and inverse
		// transform of an impulse. Together with the squared window summed over all overlapping frames this
		// gives the overlap-add gain.
		TimeBuffer[0] = 1.0f;
		FFT->ForwardRealToComplex(TimeBuffer.GetData(), SpectrumL.GetData());
		FFT->InverseComplexToReal(SpectrumL.GetData(), TimeBuffer.GetData());
		const float RoundTripGain = TimeBuffer[0];
		FMemory::Memzero(TimeBuffer.GetData(), TimeBuffer.Num() * sizeof(float));
		if (!FMath::IsFinite(RoundTripGain) || !(RoundTripGain > 0.0f))
		{
			UE_LOGF(LogAudioUpmixer, Warning, "The FFT algorithm does not reproduce its input (round trip gain %f).", RoundTripGain);
			FFT.Reset();
			return false;
		}

		// Periodic sqrt-Hann window, used for both analysis and synthesis.
		Window.SetNumUninitialized(AudioUpmixer::FFTSize);
		for (int32 i = 0; i < AudioUpmixer::FFTSize; ++i)
		{
			Window[i] = FMath::Sqrt(0.5f * (1.0f - FMath::Cos(UE_TWO_PI * i / AudioUpmixer::FFTSize)));
		}

		float WindowPowerSum = 0.0f;
		for (int32 i = 0; i < AudioUpmixer::FFTSize; i += AudioUpmixer::HopSize)
		{
			WindowPowerSum += Window[i] * Window[i];
		}
		SynthesisGain = 1.0f / (WindowPowerSum * RoundTripGain);
		SynthesisWindow.SetNumUninitialized(AudioUpmixer::FFTSize);
		return true;
	}

	/**
	 * Folds the configured output gain and the overlap-add normalization into the synthesis window, and sets the
	 * per steering channel gains (the surround gain for SL, SR, BL, BR).
	 */
	void UpdateOutputGain()
	{
		const float OutputGain = FMath::Pow(10.0f, Config.OutputGainDb / 20.0f);
		for (int32 i = 0; i < AudioUpmixer::FFTSize; ++i)
		{
			SynthesisWindow[i] = Window[i] * SynthesisGain * OutputGain;
		}

		const float SurroundGain = FMath::Pow(10.0f, Config.SurroundGainDb / 20.0f);
		for (int32 Channel = 0; Channel < AudioUpmixer::NumSteeringChannels; ++Channel)
		{
			// Steering channel order: FL, FR, C, SL, SR, BL, BR.
			ChannelGains[Channel] = Channel >= 3 ? SurroundGain : 1.0f;
		}
		LfeChannelGain = FMath::Pow(10.0f, Config.LfeGainDb / 20.0f);
	}

	/** Maps NaN and infinity to silence and limits the magnitude, so that bad input cannot poison the smoothed gains. */
	static float Sanitize(float Value)
	{
		return FMath::IsFinite(Value) ? FMath::Clamp(Value, -AudioUpmixer::MaxInputMagnitude, AudioUpmixer::MaxInputMagnitude) : 0.0f;
	}

	int32 GetNumOutputChannels() const
	{
		return Config.Layout == EAudioUpmixLayout::Surround_7_1 ? 8 : 6;
	}

	bool HasPendingData() const
	{
		return !Pending.IsEmpty() || !OutputQueue.IsEmpty() || bDraining;
	}

	void ResetState()
	{
		// The stream is kept in "padded" coordinates: position 0 is the first pre-roll frame, so the first real frame is PreRoll.
		InputL.Reset();
		InputR.Reset();
		InputL.SetNumZeroed(AudioUpmixer::PreRoll);
		InputR.SetNumZeroed(AudioUpmixer::PreRoll);
		InputBase = 0;

		for (TArray<float>& Ola : OverlapAdd)
		{
			Ola.Reset();
		}
		OverlapAddBase = 0;
		OutputPosition = AudioUpmixer::PreRoll;

		NumFramesRun = 0;
		Pending.Reset();
		OutputQueue.Reset();
		SampleRate = 0;
		bDraining = false;

		for (TArray<float>& Gains : SmoothedGains)
		{
			Gains.Init(-1.0f, AudioUpmixer::NumBins);
		}
		LfeWeights.Init(0.0f, AudioUpmixer::NumBins);

		BuildSteeringTables();
	}

	/** Converts the steering tables of the configured layout to amplitudes. */
	void BuildSteeringTables()
	{
		using namespace AudioUpmixer;

		const bool bIs71 = Config.Layout == EAudioUpmixLayout::Surround_7_1;
		const float (*Full)[NumSteeringChannels] = bIs71 ? SteeringFull71 : SteeringFull51;
		const float (*Half)[NumSteeringChannels] = bIs71 ? SteeringHalf71 : SteeringHalf51;
		for (int32 Knot = 0; Knot < NumFullPhaseKnots; ++Knot)
		{
			for (int32 Channel = 0; Channel < NumSteeringChannels; ++Channel)
			{
				FullGains[Knot][Channel] = Full[Knot][Channel] > -99.0f ? FMath::Pow(10.0f, Full[Knot][Channel] / 20.0f) : 0.0f;
			}
		}
		for (int32 Knot = 0; Knot < NumHalfPhaseKnots; ++Knot)
		{
			for (int32 Channel = 0; Channel < NumSteeringChannels; ++Channel)
			{
				HalfGains[Knot][Channel] = Half[Knot][Channel] > -99.0f ? FMath::Pow(10.0f, Half[Knot][Channel] / 20.0f) : 0.0f;
			}
		}
	}

	/** Linear interpolation between the knots of a steering table for a phase offset. */
	template <int32 NumChannels, int32 NumKnots>
	static void InterpolatePhase(const float (&Table)[NumKnots][AudioUpmixer::NumSteeringChannels], float StepDegrees, float PhaseDegrees, float* OutGains)
	{
		const float Position = PhaseDegrees / StepDegrees;
		const int32 Knot = FMath::Clamp(static_cast<int32>(Position), 0, NumKnots - 2);
		const float Fraction = FMath::Clamp(Position - Knot, 0.0f, 1.0f);
		for (int32 Channel = 0; Channel < NumChannels; ++Channel)
		{
			OutGains[Channel] = Table[Knot][Channel] + Fraction * (Table[Knot + 1][Channel] - Table[Knot][Channel]);
		}
	}

	/**
	 * Gains of the output channels relative to the amplitude of the louder input channel, for the louder channel being
	 * the left one. The order is FL, FR, C, SL, SR, BL, BR. Only the first NumChannels are computed (5 for 5.1, 7 for 7.1).
	 */
	template <int32 NumChannels>
	void ComputeSteeringGains(float Ratio, float PhaseDegrees, float* OutGains) const
	{
		using namespace AudioUpmixer;

		float Half[NumSteeringChannels];
		InterpolatePhase<NumChannels>(HalfGains, HalfPhaseStepDegrees, PhaseDegrees, Half);

		if (Ratio >= 0.5f)
		{
			float Full[NumSteeringChannels];
			InterpolatePhase<NumChannels>(FullGains, FullPhaseStepDegrees, PhaseDegrees, Full);
			const float Weight = (Ratio - 0.5f) * 2.0f;
			for (int32 Channel = 0; Channel < NumChannels; ++Channel)
			{
				OutGains[Channel] = Half[Channel] + Weight * (Full[Channel] - Half[Channel]);
			}
		}
		else
		{
			// Toward a signal that only the left channel has, which stays in the front left channel.
			const float Weight = Ratio * 2.0f;
			for (int32 Channel = 0; Channel < NumChannels; ++Channel)
			{
				OutGains[Channel] = Half[Channel] * Weight + (Channel == 0 ? 1.0f - Weight : 0.0f);
			}
		}
	}

	/** Computes the share of each bin that is moved to the LFE channel. */
	void BuildLfeWeights()
	{
		LfeWeights.Init(0.0f, AudioUpmixer::NumBins);
		if (!Config.bUseLfe)
		{
			return;
		}

		// The LFE channel is fully open up to the low end, closed from the upper end, and follows a raised cosine
		// in between.
		const float BinHz = static_cast<float>(SampleRate) / AudioUpmixer::FFTSize;
		const float StartBin = Config.LfeLowEndHz / BinHz;
		const float StopBin = Config.LfeUpperEndHz / BinHz;
		for (int32 Bin = 0; Bin < AudioUpmixer::NumBins; ++Bin)
		{
			if (Bin <= StartBin)
			{
				LfeWeights[Bin] = 1.0f;
			}
			else if (Bin < StopBin)
			{
				LfeWeights[Bin] = 0.5f * (1.0f + FMath::Cos(UE_PI * (Bin - StartBin) / (StopBin - StartBin)));
			}
		}
	}

	/** Runs all STFT frames for which input is available. */
	void RunFrames()
	{
		while (InputBase + InputL.Num() >= (int64)NumFramesRun * AudioUpmixer::HopSize + AudioUpmixer::FFTSize)
		{
			ProcessFrame();
			++NumFramesRun;
		}

		// Input before the next frame is not needed any more.
		const int32 NumDrop = (int32)FMath::Clamp<int64>((int64)NumFramesRun * AudioUpmixer::HopSize - InputBase, 0, InputL.Num());
		InputL.RemoveAt(0, NumDrop, EAllowShrinking::No);
		InputR.RemoveAt(0, NumDrop, EAllowShrinking::No);
		InputBase += NumDrop;
	}

	/** Steers a single bin. Used for the bins that do not fill a vector of four. */
	void ProcessBinScalar(int32 Bin, bool bIs71)
	{
		using namespace AudioUpmixer;

		const int32 NumSteered = bIs71 ? 7 : 5;
		const FBin L = { SpectrumL[2 * Bin], SpectrumL[2 * Bin + 1] };
		const FBin R = { SpectrumR[2 * Bin], SpectrumR[2 * Bin + 1] };
		const float PowerL = L.r * L.r + L.i * L.i;
		const float PowerR = R.r * R.r + R.i * R.i;
		const float MagL = FMath::Sqrt(PowerL);
		const float MagR = FMath::Sqrt(PowerR);
		const float Dominant = FMath::Max(MagL, MagR);

		// The steering gains of the bin depend on the level ratio of the two input channels and on the phase
		// offset between them. The louder channel is the near side. The gains are smoothed over time.
		if (PowerL + PowerR > Epsilon)
		{
			const bool bRightIsLouder = MagR > MagL;
			const float LevelRatio = FMath::Min(MagL, MagR) / Dominant;
			// L * conj(R)
			const float CrossRe = L.r * R.r + L.i * R.i;
			const float CrossIm = L.i * R.r - L.r * R.i;
			const float PhaseDegrees = AbsAngleDegrees(CrossRe, FMath::Abs(CrossIm));

			float Gains[NumSteeringChannels];
			if (bIs71)
			{
				ComputeSteeringGains<7>(LevelRatio, PhaseDegrees, Gains);
			}
			else
			{
				ComputeSteeringGains<5>(LevelRatio, PhaseDegrees, Gains);
			}
			if (bRightIsLouder)
			{
				Swap(Gains[0], Gains[1]);
				Swap(Gains[3], Gains[4]);
				if (bIs71)
				{
					Swap(Gains[5], Gains[6]);
				}
			}
			for (int32 Channel = 0; Channel < NumSteered; ++Channel)
			{
				float& Smoothed = SmoothedGains[Channel][Bin];
				Smoothed = Smoothed < 0.0f ? Gains[Channel] : Smoothed + SteeringSmoothing * (Gains[Channel] - Smoothed);
			}
		}

		// The outputs take the phase of the input channel they belong to. The center takes the phase of the sum.
		// A channel that is (nearly) silent has no meaningful phase. Its outputs can still carry a decaying residual of
		// the smoothed gains, which takes the phase of the louder channel so that it stays coherent with the signal.
		const float PhaseThreshold = FMath::Max(Epsilon, WeakChannelRatio * Dominant);
		const bool bHasPhaseL = MagL > PhaseThreshold;
		const bool bHasPhaseR = MagR > PhaseThreshold;
		const FBin OwnL = bHasPhaseL ? FBin{ L.r / MagL, L.i / MagL } : FBin{ 1.0f, 0.0f };
		const FBin OwnR = bHasPhaseR ? FBin{ R.r / MagR, R.i / MagR } : FBin{ 1.0f, 0.0f };
		const FBin DirL = bHasPhaseL ? OwnL : (bHasPhaseR ? OwnR : FBin{ 1.0f, 0.0f });
		const FBin DirR = bHasPhaseR ? OwnR : (bHasPhaseL ? OwnL : FBin{ 1.0f, 0.0f });
		const FBin Sum = { L.r + R.r, L.i + R.i };
		const float MagSum = FMath::Sqrt(Sum.r * Sum.r + Sum.i * Sum.i);
		const FBin DirSum = MagSum > Epsilon ? FBin{ Sum.r / MagSum, Sum.i / MagSum } : (MagL >= MagR ? DirL : DirR);

		// The steering tables decide how a bin is distributed, but not its level: scale the gains so that the energy of
		// the steered channels equals the energy of the input, (|L|^2 + |R|^2) / Dominant^2 = 1 + Ratio^2.
		float SteeredEnergy = 0.0f;
		for (int32 Channel = 0; Channel < NumSteered; ++Channel)
		{
			const float Gain = FMath::Max(0.0f, SmoothedGains[Channel][Bin]);
			SteeredEnergy += Gain * Gain;
		}
		const float Ratio = FMath::Min(MagL, MagR) / FMath::Max(Dominant, 1.0e-30f);
		const float Normalization = FMath::Sqrt((1.0f + Ratio * Ratio) / FMath::Max(SteeredEnergy, Epsilon));

		// Take the bass out of the main channels if it is fed to the LFE channel. Only the coherent part of the bass is
		// moved, measured as |L + R| / (|L| + |R|): 1 if the channels are in phase or only one of them has bass, 0 if they
		// have the same level and opposite phase, and in between it changes smoothly. Content that cancels in the sum stays
		// in the main channels.
		// The LFE channel gets the moved share of the input level with the phase of the sum, so that bass keeps its level
		// whether it is centered or panned. The amplitudes of the LFE and main channels add up to one, so that the bass
		// has a flat level through the transition when they play together. LfeChannelGain (LfeGainDb) compensates the
		// gain that playback systems may apply to the LFE channel.
		const float LfeWeight = LfeWeights[Bin];
		const float Coherence = FMath::Min(1.0f, MagSum / FMath::Max(MagL + MagR, 1.0e-30f));
		const float LfeShare = LfeWeight * Coherence;
		const float MainGain = Dominant * Normalization * (1.0f - LfeShare);
		const float LfeGain = LfeShare * FMath::Sqrt(PowerL + PowerR) * LfeChannelGain;

		auto Steered = [this, Bin, MainGain](int32 Channel, int32 SteeringChannel, const FBin& Dir)
		{
			const float Gain = FMath::Max(0.0f, SmoothedGains[SteeringChannel][Bin]) * MainGain * ChannelGains[SteeringChannel];
			OutSpectra[Channel][2 * Bin] = Gain * Dir.r;
			OutSpectra[Channel][2 * Bin + 1] = Gain * Dir.i;
		};
		Steered(FrontLeft, 0, DirL);
		Steered(FrontRight, 1, DirR);
		Steered(Center, 2, DirSum);
		Steered(SideLeft, 3, DirL);
		Steered(SideRight, 4, DirR);
		OutSpectra[Lfe][2 * Bin] = LfeGain * DirSum.r;
		OutSpectra[Lfe][2 * Bin + 1] = LfeGain * DirSum.i;
		if (bIs71)
		{
			Steered(BackLeft, 5, DirL);
			Steered(BackRight, 6, DirR);
		}
	}

	/** Out[i] = A[i] * B[i]. Count must be a multiple of four. The buffers need no alignment. */
	static void MultiplyArrays(const float* A, const float* B, float* Out, int32 Count)
	{
		for (int32 i = 0; i < Count; i += 4)
		{
			VectorStore(VectorMultiply(VectorLoad(A + i), VectorLoad(B + i)), Out + i);
		}
	}

	/** Accumulator[i] += A[i] * B[i]. Count must be a multiple of four. The buffers need no alignment. */
	static void MultiplyAddArrays(const float* A, const float* B, float* Accumulator, int32 Count)
	{
		for (int32 i = 0; i < Count; i += 4)
		{
			VectorStore(VectorAdd(VectorLoad(Accumulator + i), VectorMultiply(VectorLoad(A + i), VectorLoad(B + i))), Accumulator + i);
		}
	}

	/** Splits four interleaved complex bins into vectors of the real and the imaginary parts. */
	static void LoadBins4(const float* Interleaved, VectorRegister4Float& OutRe, VectorRegister4Float& OutIm)
	{
		const VectorRegister4Float Bins01 = VectorLoad(Interleaved);
		const VectorRegister4Float Bins23 = VectorLoad(Interleaved + 4);
		OutRe = VectorShuffle(Bins01, Bins23, 0, 2, 0, 2);
		OutIm = VectorShuffle(Bins01, Bins23, 1, 3, 1, 3);
	}

	/** Writes four complex bins as interleaved real and imaginary parts. */
	static void StoreBins4(VectorRegister4Float Re, VectorRegister4Float Im, float* Interleaved)
	{
		const VectorRegister4Float Low = VectorShuffle(Re, Im, 0, 1, 0, 1);
		const VectorRegister4Float High = VectorShuffle(Re, Im, 2, 3, 2, 3);
		VectorStore(VectorShuffle(Low, Low, 0, 2, 1, 3), Interleaved);
		VectorStore(VectorShuffle(High, High, 0, 2, 1, 3), Interleaved + 4);
	}

	/** |atan2(Im, Re)| in degrees for four values at once, see AbsAngleDegrees(). */
	static VectorRegister4Float AbsAngleDegrees4(VectorRegister4Float Re, VectorRegister4Float AbsIm)
	{
		const VectorRegister4Float Tiny = VectorSetFloat1(1.0e-30f);
		const VectorRegister4Float AbsRe = VectorAbs(Re);
		const VectorRegister4Float Larger = VectorMax(AbsRe, AbsIm);
		const VectorRegister4Float T = VectorDivide(VectorMin(AbsRe, AbsIm), VectorMax(Larger, Tiny));
		const VectorRegister4Float T2 = VectorMultiply(T, T);
		VectorRegister4Float Poly = VectorSetFloat1(-0.0117191344f);
		Poly = VectorAdd(VectorSetFloat1(0.0526473492f), VectorMultiply(T2, Poly));
		Poly = VectorAdd(VectorSetFloat1(-0.116426481f), VectorMultiply(T2, Poly));
		Poly = VectorAdd(VectorSetFloat1(0.193540377f), VectorMultiply(T2, Poly));
		Poly = VectorAdd(VectorSetFloat1(-0.332622828f), VectorMultiply(T2, Poly));
		Poly = VectorAdd(VectorSetFloat1(0.999977219f), VectorMultiply(T2, Poly));
		VectorRegister4Float Angle = VectorMultiply(T, Poly);
		Angle = VectorSelect(VectorCompareGT(AbsIm, AbsRe), VectorSubtract(VectorSetFloat1(UE_HALF_PI), Angle), Angle);
		Angle = VectorSelect(VectorCompareGT(VectorZeroFloat(), Re), VectorSubtract(VectorSetFloat1(UE_PI), Angle), Angle);
		return VectorMultiply(Angle, VectorSetFloat1(180.0f / UE_PI));
	}

	/**
	 * Steers four consecutive bins (starting at an index that is a multiple of four) to the output channels.
	 * Does the same as four calls of ProcessBinScalar(), but the spectrum maths runs on vectors. Only the lookup in the
	 * steering tables is done per bin.
	 */
	template <int32 NumSteered>
	void ProcessBins4(int32 Bin)
	{
		using namespace AudioUpmixer;

		VectorRegister4Float Lr, Li, Rr, Ri;
		LoadBins4(&SpectrumL[2 * Bin], Lr, Li);
		LoadBins4(&SpectrumR[2 * Bin], Rr, Ri);

		const VectorRegister4Float Zero = VectorZeroFloat();
		const VectorRegister4Float One = VectorSetFloat1(1.0f);
		const VectorRegister4Float Eps = VectorSetFloat1(Epsilon);
		const VectorRegister4Float Tiny = VectorSetFloat1(1.0e-30f);

		const VectorRegister4Float PowerL = VectorAdd(VectorMultiply(Lr, Lr), VectorMultiply(Li, Li));
		const VectorRegister4Float PowerR = VectorAdd(VectorMultiply(Rr, Rr), VectorMultiply(Ri, Ri));
		const VectorRegister4Float MagL = VectorSqrt(PowerL);
		const VectorRegister4Float MagR = VectorSqrt(PowerR);
		const VectorRegister4Float PowerSum = VectorAdd(PowerL, PowerR);
		const VectorRegister4Float Dominant = VectorMax(MagL, MagR);

		// The steering gains of the bins depend on the level ratio and the phase offset between the input channels.
		const VectorRegister4Float Ratio = VectorDivide(VectorMin(MagL, MagR), VectorMax(Dominant, Tiny));
		alignas(16) float Ratios[4];
		alignas(16) float Phases[4];
		alignas(16) float RightLouder[4];
		alignas(16) float Valid[4];
		{
			const VectorRegister4Float CrossRe = VectorAdd(VectorMultiply(Lr, Rr), VectorMultiply(Li, Ri));
			const VectorRegister4Float CrossIm = VectorSubtract(VectorMultiply(Li, Rr), VectorMultiply(Lr, Ri));
			VectorStoreAligned(Ratio, Ratios);
			VectorStoreAligned(AbsAngleDegrees4(CrossRe, VectorAbs(CrossIm)), Phases);
			VectorStoreAligned(VectorSelect(VectorCompareGT(MagR, MagL), One, Zero), RightLouder);
			VectorStoreAligned(VectorSelect(VectorCompareGT(PowerSum, Eps), One, Zero), Valid);
		}

		alignas(16) float Gains[NumSteered][4];
		for (int32 Lane = 0; Lane < 4; ++Lane)
		{
			float LaneGains[NumSteeringChannels];
			ComputeSteeringGains<NumSteered>(Ratios[Lane], Phases[Lane], LaneGains);
			if (RightLouder[Lane] != 0.0f)
			{
				Swap(LaneGains[0], LaneGains[1]);
				Swap(LaneGains[3], LaneGains[4]);
				if (NumSteered == 7)
				{
					Swap(LaneGains[5], LaneGains[6]);
				}
			}
			for (int32 Channel = 0; Channel < NumSteered; ++Channel)
			{
				Gains[Channel][Lane] = LaneGains[Channel];
			}
		}

		// Smooth the gains over time, but only for the bins that carry a signal.
		const VectorRegister4Float ValidMask = VectorCompareGT(VectorLoadAligned(Valid), Zero);
		const VectorRegister4Float Smoothing = VectorSetFloat1(SteeringSmoothing);
		VectorRegister4Float SteeredEnergy = Zero;
		for (int32 Channel = 0; Channel < NumSteered; ++Channel)
		{
			float* Smoothed = &SmoothedGains[Channel][Bin];
			const VectorRegister4Float Current = VectorLoad(Smoothed);
			const VectorRegister4Float Target = VectorLoadAligned(Gains[Channel]);
			const VectorRegister4Float Moved = VectorAdd(Current, VectorMultiply(Smoothing, VectorSubtract(Target, Current)));
			const VectorRegister4Float Updated = VectorSelect(VectorCompareGT(Zero, Current), Target, Moved);
			const VectorRegister4Float Stored = VectorSelect(ValidMask, Updated, Current);
			VectorStore(Stored, Smoothed);
			const VectorRegister4Float Gain = VectorMax(Zero, Stored);
			SteeredEnergy = VectorAdd(SteeredEnergy, VectorMultiply(Gain, Gain));
		}

		// The steering tables decide how a bin is distributed, but not its level: scale the gains so that the energy of
		// the steered channels equals the energy of the input, (|L|^2 + |R|^2) / Dominant^2 = 1 + Ratio^2.
		const VectorRegister4Float Normalization = VectorSqrt(VectorDivide(VectorAdd(One, VectorMultiply(Ratio, Ratio)), VectorMax(SteeredEnergy, Eps)));

		// The outputs take the phase of the input channel they belong to. The center takes the phase of the sum.
		// A channel that is (nearly) silent has no meaningful phase. Its outputs can still carry a decaying residual of
		// the smoothed gains, which takes the phase of the louder channel so that it stays coherent with the signal.
		const VectorRegister4Float PhaseThreshold = VectorMax(Eps, VectorMultiply(VectorSetFloat1(WeakChannelRatio), Dominant));
		const VectorRegister4Float MaskL = VectorCompareGT(MagL, PhaseThreshold);
		const VectorRegister4Float MaskR = VectorCompareGT(MagR, PhaseThreshold);
		const VectorRegister4Float SafeL = VectorMax(MagL, Tiny);
		const VectorRegister4Float SafeR = VectorMax(MagR, Tiny);
		const VectorRegister4Float OwnLr = VectorDivide(Lr, SafeL);
		const VectorRegister4Float OwnLi = VectorDivide(Li, SafeL);
		const VectorRegister4Float OwnRr = VectorDivide(Rr, SafeR);
		const VectorRegister4Float OwnRi = VectorDivide(Ri, SafeR);
		const VectorRegister4Float DirLr = VectorSelect(MaskL, OwnLr, VectorSelect(MaskR, OwnRr, One));
		const VectorRegister4Float DirLi = VectorSelect(MaskL, OwnLi, VectorSelect(MaskR, OwnRi, Zero));
		const VectorRegister4Float DirRr = VectorSelect(MaskR, OwnRr, VectorSelect(MaskL, OwnLr, One));
		const VectorRegister4Float DirRi = VectorSelect(MaskR, OwnRi, VectorSelect(MaskL, OwnLi, Zero));
		const VectorRegister4Float SumRe = VectorAdd(Lr, Rr);
		const VectorRegister4Float SumIm = VectorAdd(Li, Ri);
		const VectorRegister4Float MagSum = VectorSqrt(VectorAdd(VectorMultiply(SumRe, SumRe), VectorMultiply(SumIm, SumIm)));
		const VectorRegister4Float MaskSum = VectorCompareGT(MagSum, Eps);
		const VectorRegister4Float LeftNearer = VectorCompareGE(MagL, MagR);
		const VectorRegister4Float SafeSum = VectorMax(MagSum, Tiny);
		const VectorRegister4Float DirSumRe = VectorSelect(MaskSum, VectorDivide(SumRe, SafeSum), VectorSelect(LeftNearer, DirLr, DirRr));
		const VectorRegister4Float DirSumIm = VectorSelect(MaskSum, VectorDivide(SumIm, SafeSum), VectorSelect(LeftNearer, DirLi, DirRi));

		// Take the bass out of the main channels if it is fed to the LFE channel. Only the coherent part of the bass is
		// moved, measured as |L + R| / (|L| + |R|): 1 if the channels are in phase or only one of them has bass, 0 if they
		// have the same level and opposite phase, and in between it changes smoothly. Content that cancels in the sum stays
		// in the main channels.
		// The LFE channel gets the moved share of the input level with the phase of the sum, so that bass keeps its level
		// whether it is centered or panned. The amplitudes of the LFE and main channels add up to one, so that the bass
		// has a flat level through the transition when they play together. LfeChannelGain (LfeGainDb) compensates the
		// gain that playback systems may apply to the LFE channel.
		const VectorRegister4Float LfeWeight = VectorLoad(&LfeWeights[Bin]);
		const VectorRegister4Float Coherence = VectorMin(One, VectorDivide(MagSum, VectorMax(VectorAdd(MagL, MagR), Tiny)));
		const VectorRegister4Float LfeShare = VectorMultiply(LfeWeight, Coherence);
		const VectorRegister4Float MainGain = VectorMultiply(VectorMultiply(Dominant, Normalization), VectorSubtract(One, LfeShare));
		const VectorRegister4Float LfeGain = VectorMultiply(VectorMultiply(LfeShare, VectorSqrt(PowerSum)), VectorSetFloat1(LfeChannelGain));

		auto Steered = [this, Bin, Zero, MainGain](int32 Channel, int32 SteeringChannel, VectorRegister4Float DirRe, VectorRegister4Float DirIm)
		{
			const VectorRegister4Float Gain = VectorMultiply(VectorMultiply(VectorMax(Zero, VectorLoad(&SmoothedGains[SteeringChannel][Bin])), MainGain),
				VectorSetFloat1(ChannelGains[SteeringChannel]));
			StoreBins4(VectorMultiply(Gain, DirRe), VectorMultiply(Gain, DirIm), &OutSpectra[Channel][2 * Bin]);
		};
		Steered(FrontLeft, 0, DirLr, DirLi);
		Steered(FrontRight, 1, DirRr, DirRi);
		Steered(Center, 2, DirSumRe, DirSumIm);
		Steered(SideLeft, 3, DirLr, DirLi);
		Steered(SideRight, 4, DirRr, DirRi);
		StoreBins4(VectorMultiply(LfeGain, DirSumRe), VectorMultiply(LfeGain, DirSumIm), &OutSpectra[Lfe][2 * Bin]);
		if (NumSteered == 7)
		{
			Steered(BackLeft, 5, DirLr, DirLi);
			Steered(BackRight, 6, DirRr, DirRi);
		}
	}


	/** Analyzes one STFT frame, steers the bins to the output channels and overlap-adds the result. */
	void ProcessFrame()
	{
		using namespace AudioUpmixer;

		const int64 FrameStart = (int64)NumFramesRun * HopSize;
		const int32 InputOffset = (int32)(FrameStart - InputBase);
		const int32 NumOut = GetNumOutputChannels();
		const bool bIs71 = NumOut == 8;

		MultiplyArrays(&InputL[InputOffset], Window.GetData(), TimeBuffer.GetData(), FFTSize);
		FFT->ForwardRealToComplex(TimeBuffer.GetData(), SpectrumL.GetData());
		MultiplyArrays(&InputR[InputOffset], Window.GetData(), TimeBuffer.GetData(), FFTSize);
		FFT->ForwardRealToComplex(TimeBuffer.GetData(), SpectrumR.GetData());

		const int32 NumVectorBins = NumBins & ~3;
		for (int32 Bin = 0; Bin < NumVectorBins; Bin += 4)
		{
			if (bIs71)
			{
				ProcessBins4<7>(Bin);
			}
			else
			{
				ProcessBins4<5>(Bin);
			}
		}
		for (int32 Bin = NumVectorBins; Bin < NumBins; ++Bin)
		{
			ProcessBinScalar(Bin, bIs71);
		}

		const int64 FrameEnd = FrameStart + FFTSize;
		for (int32 Channel = 0; Channel < NumOut; ++Channel)
		{
			FFT->InverseComplexToReal(OutSpectra[Channel].GetData(), TimeBuffer.GetData());

			TArray<float>& Ola = OverlapAdd[Channel];
			if (Ola.Num() < FrameEnd - OverlapAddBase)
			{
				Ola.SetNumZeroed((int32)(FrameEnd - OverlapAddBase));
			}
			float* Dest = Ola.GetData() + (int32)(FrameStart - OverlapAddBase);
			MultiplyAddArrays(TimeBuffer.GetData(), SynthesisWindow.GetData(), Dest, FFTSize);
		}
	}

	/** Moves all output packets whose frames are complete to the output queue. */
	void EmitReadyPackets()
	{
		const int32 NumOut = GetNumOutputChannels();

		// Everything before the next STFT frame is complete.
		const int64 CompleteEnd = (int64)NumFramesRun * AudioUpmixer::HopSize;

		bool bEmitted = false;
		while (!Pending.IsEmpty() && CompleteEnd - OutputPosition >= Pending[0].NumFrames)
		{
			const FPacketInfo& Info = Pending[0];
			const int32 Offset = (int32)(OutputPosition - OverlapAddBase);

			TArray<float> Data;
			Data.SetNumUninitialized((int32)Info.NumFrames * NumOut);
			for (int32 Channel = 0; Channel < NumOut && Info.NumFrames > 0; ++Channel)
			{
				check(Offset >= 0 && (int64)Offset + Info.NumFrames <= OverlapAdd[Channel].Num());
				const float* Source = OverlapAdd[Channel].GetData() + Offset;
				for (uint32 i = 0; i < Info.NumFrames; ++i)
				{
					Data[i * NumOut + Channel] = Source[i];
				}
			}

			OutputQueue.Add(MakeShared<FUpmixedAudioSample, ESPMode::ThreadSafe>(
				MoveTemp(Data), NumOut, SampleRate, Info.Duration, Info.Time, Info.Timecode, Info.OutputProtection));

			OutputPosition += Info.NumFrames;
			Pending.RemoveAt(0);
			bEmitted = true;
		}

		if (bEmitted)
		{
			// Drop what was consumed (this includes the pre-roll).
			for (TArray<float>& Ola : OverlapAdd)
			{
				Ola.RemoveAt(0, (int32)FMath::Min<int64>(OutputPosition - OverlapAddBase, Ola.Num()), EAllowShrinking::No);
			}
			OverlapAddBase = OutputPosition;
		}
	}

private:
	FAudioUpmixConfig Config;

	TUniquePtr<Audio::IFFTAlgorithm> FFT;
	TArray<float> Window;
	float SynthesisGain = 1.0f;

	/** Window * overlap-add normalization * linear gain of the configured OutputGainDb. */
	TArray<float> SynthesisWindow;

	/** Linear gain per steering channel: 1 for FL, FR, C and the one of the configured SurroundGainDb for SL, SR, BL, BR. */
	float ChannelGains[AudioUpmixer::NumSteeringChannels] = { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f };

	/** Linear gain of the configured LfeGainDb. */
	float LfeChannelGain = 1.0f;

	/** Stream (in padded coordinates) that is waiting to be analyzed. InputBase is the position of its first frame. */
	TArray<float> InputL;
	TArray<float> InputR;
	int64 InputBase = 0;

	/** Overlap-add buffers per output channel. OverlapAddBase is the position of their first frame. */
	TArray<float> OverlapAdd[AudioUpmixer::MaxOutputChannels];
	int64 OverlapAddBase = 0;

	/** Position of the next frame to output. */
	int64 OutputPosition = 0;

	int64 NumFramesRun = 0;
	uint32 SampleRate = 0;
	bool bDraining = false;

	/** Whether Configure() has succeeded. Nothing is processed before. */
	bool bConfigured = false;

	TArray<FPacketInfo> Pending;
	TArray<TSharedRef<FUpmixedAudioSample, ESPMode::ThreadSafe>> OutputQueue;

	/** Steering tables of the layout as amplitudes. */
	float FullGains[AudioUpmixer::NumFullPhaseKnots][AudioUpmixer::NumSteeringChannels] = {};
	float HalfGains[AudioUpmixer::NumHalfPhaseKnots][AudioUpmixer::NumSteeringChannels] = {};

	/** Per-bin smoothed steering gains of the output channels (-1 if not yet set) and LFE shares. */
	TArray<float> SmoothedGains[AudioUpmixer::NumSteeringChannels];
	TArray<float> LfeWeights;

	/** Scratch buffers. */
	Audio::FAlignedFloatBuffer TimeBuffer;
	Audio::FAlignedFloatBuffer SpectrumL;
	Audio::FAlignedFloatBuffer SpectrumR;
	Audio::FAlignedFloatBuffer OutSpectra[AudioUpmixer::MaxOutputChannels];
};

FAudioUpmixer::FAudioUpmixer()
	: Impl(MakeUnique<FImpl>())
{
}

FAudioUpmixer::~FAudioUpmixer() = default;

bool FAudioUpmixer::Configure(const FAudioUpmixConfig& InConfig)
{
	return Impl->Configure(InConfig);
}

const FAudioUpmixConfig& FAudioUpmixer::GetConfig() const
{
	return Impl->GetConfig();
}

bool FAudioUpmixer::ProcessInput(const TSharedRef<IMediaAudioSample, ESPMode::ThreadSafe>& Sample)
{
	return Impl->ProcessInput(Sample);
}

bool FAudioUpmixer::IsOutputAvailable() const
{
	return Impl->IsOutputAvailable();
}

TSharedPtr<IMediaAudioSample, ESPMode::ThreadSafe> FAudioUpmixer::GetOutput()
{
	return Impl->GetOutput();
}

TSharedPtr<IMediaAudioSample, ESPMode::ThreadSafe> FAudioUpmixer::Flush(bool bFadeOut)
{
	return Impl->Flush(bFadeOut);
}

void FAudioUpmixer::Reset()
{
	Impl->Reset();
}
