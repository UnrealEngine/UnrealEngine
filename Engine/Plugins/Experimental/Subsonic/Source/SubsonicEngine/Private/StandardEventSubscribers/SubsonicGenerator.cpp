// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicGenerator.h"

#include "DSP/Dsp.h"
#include "DSP/FloatArrayMath.h"
#include "IAudioMixerGeneratorSource.h"
#include "StandardEventSubscribers/SubsonicWaveGenerator.h"
#include "StructUtils/PropertyBag.h"
#include "SubsonicBuiltInParameters.h"
#include "SubsonicCoreLog.h"
#include "SubsonicParameterStore.h"

namespace UE::Subsonic
{
	namespace GeneratorPrivate
	{
		bool TryGetBagFloat(const FInstancedPropertyBag& InBag, const FPropertyBagPropertyDesc& Desc, float& OutValue)
		{
			if (Desc.ValueType == EPropertyBagPropertyType::Float)
			{
				TValueOrError<float, EPropertyBagResult> Result = InBag.GetValueFloat(Desc);
				if (Result.HasValue())
				{
					OutValue = Result.GetValue();
					return true;
				}
			}
			else if (Desc.ValueType == EPropertyBagPropertyType::Double)
			{
				TValueOrError<double, EPropertyBagResult> Result = InBag.GetValueDouble(Desc);
				if (Result.HasValue())
				{
					OutValue = static_cast<float>(Result.GetValue());
					return true;
				}
			}
			return false;
		}
	} // namespace GeneratorPrivate

	const TMap<FName, FSubsonicGenerator::FBuiltInParamHandler>& FSubsonicGenerator::GetBuiltInParams()
	{
		static const TMap<FName, FBuiltInParamHandler> Map =
		{
			{ BuiltInParameters::Volume,         &FSubsonicGenerator::SetVolume },
			{ BuiltInParameters::PitchShift,     &FSubsonicGenerator::SetPitchShift },
			{ BuiltInParameters::HighpassCutoff, &FSubsonicGenerator::SetHighpassCutoff },
			{ BuiltInParameters::LowpassCutoff,  &FSubsonicGenerator::SetLowpassCutoff },
			{ BuiltInParameters::FadeOutTime,    &FSubsonicGenerator::SetFadeOutTime },
		};
		return Map;
	}

	FSubsonicGenerator::FSubsonicGenerator(TSharedRef<FWaveGenerator> InWave, float InSampleRate)
		: InnerGenerator(InWave)
		, bGraphReady(true) // Wave path: no graph to wait for.
		, SampleRate(InSampleRate)
	{
		InitDSP();
	}

	FSubsonicGenerator::FSubsonicGenerator(ISoundGeneratorPtr InMetaSoundGenerator, float InSampleRate)
		: InnerGenerator(InMetaSoundGenerator)
		, bGraphReady(false) // Will be set true by the graph-set callback.
		, SampleRate(InSampleRate)
	{
		TSharedPtr<Metasound::FMetasoundGenerator, ESPMode::ThreadSafe> MSGen =
			StaticCastSharedPtr<Metasound::FMetasoundGenerator>(InMetaSoundGenerator);
		if (MSGen.IsValid())
		{
			MetaSoundGeneratorWeak = MSGen;

			// Register for notification when the MetaSound graph is compiled and ready.
			// If the graph is already built, AddGraphSetCallback fires immediately.
			GraphSetCallbackHandle = MSGen->AddGraphSetCallback(
				Metasound::FOnSetGraph::FDelegate::CreateLambda([this]()
				{
					bGraphReady.store(true, std::memory_order_release);
				}));
		}
		else
		{
			bGraphReady.store(true, std::memory_order_relaxed);
		}

		InitDSP();
	}

	FSubsonicGenerator::~FSubsonicGenerator()
	{
		if (GraphSetCallbackHandle.IsValid())
		{
			if (TSharedPtr<Metasound::FMetasoundGenerator, ESPMode::ThreadSafe> MSGen = MetaSoundGeneratorWeak.Pin())
			{
				MSGen->RemoveGraphSetCallback(GraphSetCallbackHandle);
			}
		}
	}

	void FSubsonicGenerator::InitDSP()
	{
		const int32 NumCh = InnerGenerator->GetNumChannels();

		HighpassFilter.Init(SampleRate, NumCh, Audio::EBiquadFilter::Highpass, 0.0f);
		HighpassFilter.SetEnabled(false);

		LowpassFilter.Init(SampleRate, NumCh, Audio::EBiquadFilter::Lowpass, SampleRate * 0.5f);
		LowpassFilter.SetEnabled(false);

		Resampler = MakeUnique<Audio::FRuntimeResampler>(NumCh);
		Resampler->SetFrameRatio(1.0f);
	}

	void FSubsonicGenerator::ApplyParameters(const FGeneratorSourceParameterStore& Store)
	{
		const UPropertyBag* BagStruct = Store.Parameters.GetPropertyBagStruct();
		if (!BagStruct)
		{
			return;
		}

		// Defer until the graph is ready (matters only for MetaSound paths; the wave path sets
		// bGraphReady=true in its constructor). Once ready, OnGenerateAudio drains DeferredParams.
		if (!bGraphReady.load(std::memory_order_acquire))
		{
			DeferredParams = MakeShared<FGeneratorSourceParameterStore>(Store);
			return;
		}

		const TMap<FName, FBuiltInParamHandler>& BuiltInParams = GetBuiltInParams();

		// The bag arrives pre-filtered by FInstanceSources::ApplyParameters: it only contains
		// built-in DSP names that the MetaSound graph (if any) does NOT also expose. Anything
		// else flowed through the parameter transmitter instead.
		for (const FPropertyBagPropertyDesc& Desc : BagStruct->GetPropertyDescs())
		{
			float FloatValue = 0.0f;
			if (!GeneratorPrivate::TryGetBagFloat(Store.Parameters, Desc, FloatValue))
			{
				continue;
			}

			if (const FBuiltInParamHandler* Handler = BuiltInParams.Find(Desc.Name))
			{
				(this->**Handler)(FloatValue);
			}
		}
	}

	void FSubsonicGenerator::SetVolume(float dB)
	{
		VolumeLinear = Audio::ConvertToLinear(dB);
	}

	void FSubsonicGenerator::SetPitchShift(float Semitones)
	{
		constexpr int32 PitchShiftInterpolationFrames = 64;
		const float Ratio = FMath::Pow(2.0f, Semitones / 12.0f);
		Resampler->SetFrameRatio(Ratio, PitchShiftInterpolationFrames);
		if (!FMath::IsNearlyZero(Semitones))
		{
			bPitchShiftActive = true;
		}
	}

	void FSubsonicGenerator::SetHighpassCutoff(float FreqHz)
	{
		if (FreqHz <= 0.0f)
		{
			HighpassFilter.SetEnabled(false);
		}
		else
		{
			HighpassFilter.SetEnabled(true);
			HighpassFilter.SetFrequency(FreqHz);
		}
	}

	void FSubsonicGenerator::SetLowpassCutoff(float FreqHz)
	{
		if (FreqHz <= 0.0f || FreqHz >= SampleRate * 0.5f)
		{
			LowpassFilter.SetEnabled(false);
		}
		else
		{
			LowpassFilter.SetEnabled(true);
			LowpassFilter.SetFrequency(FreqHz);
		}
	}

	void FSubsonicGenerator::SetFadeOutTime(float Seconds)
	{
		if (FMath::IsNearlyZero(FadeGainDelta))
		{
			FadeOutTimeSec = Seconds;
		}
	}

	void FSubsonicGenerator::SetSource(TWeakPtr<Audio::IAudioMixerGeneratorSource> InSource)
	{
		Source = InSource;
	}

	void FSubsonicGenerator::Play()
	{
		if (TSharedPtr<Audio::IAudioMixerGeneratorSource> SourcePtr = Source.Pin())
		{
			SourcePtr->Play();
		}
	}

	void FSubsonicGenerator::Stop()
	{
		if (FadeGainDelta != 0.0f)
		{
			return;
		}

		if (FadeOutTimeSec > 0.0f)
		{
			// Begin fade - OnGenerateAudio will null Source when fade completes.
			FadeGainDelta = 1.0f / (FadeOutTimeSec * SampleRate);
			return;
		}

		// Immediate stop.
		if (TSharedPtr<Audio::IAudioMixerGeneratorSource> SourcePtr = Source.Pin())
		{
			SourcePtr->Stop();
			Source.Reset();
		}
	}

	TWeakPtr<Audio::IAudioMixerGeneratorSource> FSubsonicGenerator::GetSource() const
	{
		return Source;
	}

	int32 FSubsonicGenerator::GenerateFromInner(float* Dest, int32 NumSamples)
	{
		// Only the MetaSound path renders whole blocks and returns 0 for a sub-block request, so it
		// needs reconciliation. A valid MetaSoundGeneratorWeak identifies that path and stays valid
		// for the generator's lifetime because InnerGenerator co-owns the same object. The wave path
		// satisfies any request in a single call and passes straight through.
		if (!MetaSoundGeneratorWeak.IsValid())
		{
			return InnerGenerator->OnGenerateAudio(Dest, NumSamples);
		}

		int32 NumWritten = 0;

		// Drain samples carried over from a previous fetch first.
		if (InnerLeftover.Num() > 0)
		{
			const int32 NumFromLeftover = FMath::Min(InnerLeftover.Num(), NumSamples);
			FMemory::Memcpy(Dest, InnerLeftover.GetData(), NumFromLeftover * sizeof(float));
			NumWritten += NumFromLeftover;

			const int32 NumLeftoverRemaining = InnerLeftover.Num() - NumFromLeftover;
			if (NumLeftoverRemaining > 0)
			{
				FMemory::Memmove(InnerLeftover.GetData(), InnerLeftover.GetData() + NumFromLeftover, NumLeftoverRemaining * sizeof(float));
			}
			InnerLeftover.SetNum(NumLeftoverRemaining, EAllowShrinking::No);
		}

		// One inner block in samples. Requesting fewer renders nothing and trips the inner
		// generator's block-size assertion, so never ask for less than this.
		const int32 BlockSizeSamples = FMath::Max(1, InnerGenerator->GetDesiredNumSamplesToRenderPerCallback());

		while (NumWritten < NumSamples)
		{
			const int32 NumNeeded = NumSamples - NumWritten;

			if (NumNeeded >= BlockSizeSamples)
			{
				// Render as many whole blocks as fit straight into the destination.
				const int32 NumBlockAligned = (NumNeeded / BlockSizeSamples) * BlockSizeSamples;
				const int32 NumProduced = InnerGenerator->OnGenerateAudio(Dest + NumWritten, NumBlockAligned);
				NumWritten += NumProduced;
				if (NumProduced < NumBlockAligned)
				{
					// Inner generator finished mid-request.
					break;
				}
			}
			else
			{
				// Sub-block remainder: render one whole block into scratch, copy what is needed,
				// and carry the rest over to the next fetch.
				InnerScratch.SetNumUninitialized(BlockSizeSamples, EAllowShrinking::No);
				const int32 NumProduced = InnerGenerator->OnGenerateAudio(InnerScratch.GetData(), BlockSizeSamples);
				if (NumProduced <= 0)
				{
					break;
				}

				const int32 NumToCopy = FMath::Min(NumNeeded, NumProduced);
				FMemory::Memcpy(Dest + NumWritten, InnerScratch.GetData(), NumToCopy * sizeof(float));
				NumWritten += NumToCopy;

				if (NumProduced > NumToCopy)
				{
					InnerLeftover.Append(InnerScratch.GetData() + NumToCopy, NumProduced - NumToCopy);
				}
			}
		}

		return NumWritten;
	}

	int32 FSubsonicGenerator::OnGenerateAudio(float* OutAudio, int32 InNumSamples)
	{
		// Apply deferred params once graph becomes ready.
		if (bGraphReady.load(std::memory_order_acquire))
		{
			if (DeferredParams)
			{
				ApplyParameters(*DeferredParams);
				DeferredParams.Reset();
			}
		}

		const int32 NumChannels = InnerGenerator->GetNumChannels();
		const int32 NumFrames = (NumChannels > 0) ? (InNumSamples / NumChannels) : InNumSamples;

		int32 Result = 0;

		// Signal chain: InnerGenerator -> [Resample/PitchShift] -> [Highpass] -> [Lowpass] -> Volume -> Output
		if (bPitchShiftActive)
		{
			// Pitch shift active: generate more/fewer inner samples, then resample to output size.
			const int32 NumInputFrames = Resampler->GetNumInputFramesNeededToProduceOutputFrames(NumFrames);
			int32 NumInputSamples = NumInputFrames * NumChannels;

			const int32 LeftoverSamples = ResampleInputBuffer.Num();
			ResampleInputBuffer.SetNumUninitialized(FMath::Max(LeftoverSamples, NumInputSamples));
			if (NumInputSamples > LeftoverSamples)
			{
				NumInputSamples = LeftoverSamples + GenerateFromInner(ResampleInputBuffer.GetData() + LeftoverSamples, NumInputSamples - LeftoverSamples);
			}
			else
			{
				NumInputSamples = LeftoverSamples;
			}

			int32 InputFramesConsumed = 0;
			int32 OutputFramesProduced = 0;
			Resampler->ProcessInterleaved(
				TArrayView<const float>(ResampleInputBuffer.GetData(), NumInputSamples),
				TArrayView<float>(OutAudio, InNumSamples),
				InputFramesConsumed,
				OutputFramesProduced);

			const int32 ProducedSamples = OutputFramesProduced * NumChannels;
			Result = ProducedSamples;

			// Save leftover frames for next run.
			const int32 InputSamplesConsumed = InputFramesConsumed * NumChannels;
			const int32 NewLeftoverSamples = NumInputSamples - InputSamplesConsumed;
			if (NewLeftoverSamples > 0)
			{
				FMemory::Memmove(ResampleInputBuffer.GetData(), ResampleInputBuffer.GetData() + InputSamplesConsumed, NewLeftoverSamples * sizeof(float));
			}
			ResampleInputBuffer.SetNum(NewLeftoverSamples, EAllowShrinking::No);
		}
		else
		{
			Result = GenerateFromInner(OutAudio, InNumSamples);
		}

		// Apply filters in-place (no-op when disabled).
		HighpassFilter.ProcessAudio(OutAudio, InNumSamples, OutAudio);
		LowpassFilter.ProcessAudio(OutAudio, InNumSamples, OutAudio);

		// Apply volume and fade-out in a single pass via SIMD-optimized ramp.
		{
			const float FadeStart = FadeGain;
			if (FadeGainDelta != 0.0f)
			{
				FadeGain = FMath::Max(0.0f, FadeGain - FadeGainDelta * NumFrames);
			}

			const float StartGain = VolumeLinear * FadeStart;
			const float EndGain = VolumeLinear * FadeGain;
			if (StartGain != 1.0f || EndGain != 1.0f)
			{
				Audio::ArrayFade(TArrayView<float>(OutAudio, InNumSamples), StartGain, EndGain);
			}
		}

		// When the generator is done (fade finished or inner generator ended),
		// stop the source and null the pointer so the subscriber knows to clean up.
		if (IsFinished())
		{
			if (TSharedPtr<Audio::IAudioMixerGeneratorSource> SourcePtr = Source.Pin())
			{
				SourcePtr->Stop();
				Source.Reset();
			}
		}

		return Result;
	}

	int32 FSubsonicGenerator::GetNumChannels() const
	{
		return InnerGenerator->GetNumChannels();
	}

	bool FSubsonicGenerator::IsFinished() const
	{
		return FadeGain <= 0.0f || InnerGenerator->IsFinished();
	}

} // namespace UE::Subsonic
