// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DSP/Filter.h"
#include "DSP/RuntimeResampler.h"
#include "MetasoundGenerator.h"
#include "Sound/SoundGenerator.h"
#include "SubsonicGeneratorSourceParameterStore.h"

#include <atomic>

namespace Audio { class IAudioMixerGeneratorSource; }

namespace UE::Subsonic
{
	class FWaveGenerator;
	struct FSubsonicParameterStore;

	/**
	 * Wrapper ISoundGenerator owning either an FWaveGenerator (pure wave player) or the generator
	 * returned by UMetaSoundSource, and applying the built-in DSP chain on top of whatever the
	 * inner generator produces:
	 *
	 *     Inner -> [Resample] -> [Highpass] -> [Lowpass] -> Volume * FadeGain -> Output
	 *
	 * THREADING. Audio state belongs to the audio render thread: Play, Stop and ApplyParameters are
	 * reached only through FSubsonicRelay, which batches a game tick's commands into a single hop
	 * and holds each target by shared pointer so it cannot be destroyed mid-flight. SetSource,
	 * GetSource and HasGraphInput are the game-thread surface. Fields commented render-thread only
	 * have no synchronization. bGraphReady is atomic; Source is also cross-thread -- set on the
	 * game thread, nulled on the render thread -- and unsynchronized.
	 *
	 * Parameter handling. ApplyParameters only ever sees built-in DSP entries; anything the
	 * MetaSound graph also exposes was routed to the parameter transmitter upstream. Volume is
	 * interpreted as Decibels (dB), not linear gain. PitchShift sets a resampler ratio and latches
	 * bPitchShiftActive, which is never cleared -- returning to zero leaves the resampling path
	 * engaged at a 1.0 ratio. LowpassCutoff disables at or above Nyquist rather than clamping.
	 * FadeOutTime is ignored while a fade is already running, so a late write cannot retime it.
	 *
	 * Graph readiness. A MetaSound graph may not exist when parameters arrive, so ApplyParameters
	 * stores a whole-store copy in DeferredParams and OnGenerateAudio drains it once the graph goes
	 * ready. That copy is last-writer-wins: successive pre-ready writes collapse to the most recent
	 * store rather than merging.
	 *
	 * Block reconciliation. The MetaSound path renders whole blocks and returns nothing for a
	 * sub-block request, while the mixer asks for arbitrary sizes, so GenerateFromInner drains
	 * carry-over, renders whole blocks straight to the destination, and renders one full block into
	 * scratch for a remainder. Never request less than a full block from the inner generator: it
	 * produces nothing and trips its own assertion. The wave path passes straight through. When
	 * pitch shift is active a second, independent carry-over buffer stacks on top for the
	 * resampler, and the callback legitimately returns fewer samples than requested.
	 *
	 * Completion. Stop begins a fade when FadeOutTime is set and returns immediately if one is
	 * already running; otherwise it stops at once. When the fade finishes or the inner generator
	 * ends, OnGenerateAudio stops the source and NULLS the Source weak pointer -- that null is the
	 * handshake telling the game thread the generator is done and the source can be reaped.
	 */
	class FSubsonicGenerator : public ISoundGenerator
	{
	public:
		// Wave path: inner generator is an FWaveGenerator (pure wave player).
		explicit FSubsonicGenerator(TSharedRef<FWaveGenerator> InWave, float InSampleRate);

		// MetaSound path: inner generator is an FMetasoundGenerator (returned by UMetaSoundSource).
		explicit FSubsonicGenerator(ISoundGeneratorPtr InMetaSoundGenerator, float InSampleRate);

		virtual ~FSubsonicGenerator() override;

		//~ Begin ISoundGenerator
		virtual int32 OnGenerateAudio(float* OutAudio, int32 InNumSamples) override;
		virtual int32 GetNumChannels() const override;
		virtual bool IsFinished() const override;
		//~ End ISoundGenerator

		// Audio render thread: apply named parameters from the store to the built-in DSP
		// handlers (Volume, PitchShift, HighpassCutoff, LowpassCutoff, FadeOutTime). Names
		// the graph already exposes are filtered out upstream by FInstanceSources::ApplyParameters,
		// so this method only ever sees DSP entries.
		void ApplyParameters(const FGeneratorSourceParameterStore& Store);

		// Game thread: returns true when the inner MetaSound graph exposes an input vertex named
		// Name, which is a vertex name and so carries the unsanitized form a bag key would have
		// mangled ("UE.Interface.NoteNumber", not "UE_Interface_NoteNumber"); callers holding a bag
		// key recover it from FSourceParameterInfo::ParameterName. Used by the subscriber's bag-split
		// logic to decide whether a built-in DSP name should route to the DSP handler or be forwarded
		// as a graph input via the parameter transmitter. Always false on the wave path or when the
		// graph isn't ready yet.
		template <typename DataType>
		bool HasGraphInput(FName Name) const
		{
			TSharedPtr<Metasound::FMetasoundGenerator, ESPMode::ThreadSafe> MSGen = MetaSoundGeneratorWeak.Pin();
			if (MSGen.IsValid())
			{
				if (bGraphReady.load(std::memory_order_acquire))
				{
					return MSGen->GetInputWriteReference<DataType>(Name).IsSet();
				}
			}

			return false;
		}

		// Game thread: associates the GeneratorSource this generator plays and stops.
		void SetSource(TWeakPtr<Audio::IAudioMixerGeneratorSource> InSource);

		// Render thread, via the relay.
		void Play();
		void Stop();

		// Game thread: returns the source weak ptr. An invalid (expired or never-set) weak ptr
		// means the generator is done and the subscriber can safely destroy the source.
		TWeakPtr<Audio::IAudioMixerGeneratorSource> GetSource() const;

	private:
		using FBuiltInParamHandler = void (FSubsonicGenerator::*)(float);
		static const TMap<FName, FBuiltInParamHandler>& GetBuiltInParams();

		// Built-in parameter handlers.
		void SetVolume(float dB);
		void SetPitchShift(float Semitones);
		void SetHighpassCutoff(float FreqHz);
		void SetLowpassCutoff(float FreqHz);
		void SetFadeOutTime(float Seconds);

		// Initializes DSP state (filters, resampler) after InnerGenerator is set.
		void InitDSP();

		// Fetches NumSamples of interleaved audio from InnerGenerator into Dest, reconciling the
		// caller's arbitrary request size against the inner generator's block size.
		int32 GenerateFromInner(float* Dest, int32 NumSamples);

		ISoundGeneratorPtr InnerGenerator;

		// Samples fetched from InnerGenerator beyond what a call consumed, drained first on the
		// next fetch. Always smaller than one inner block. Render thread only.
		TArray<float> InnerLeftover;

		// Scratch space for rendering a single inner block when satisfying a sub-block remainder.
		// Render thread only.
		TArray<float> InnerScratch;

		// Non-null for MetaSound path only.
		TWeakPtr<Metasound::FMetasoundGenerator, ESPMode::ThreadSafe> MetaSoundGeneratorWeak;

		// True once the MetaSound graph has been built and its inputs are available.
		// Set via AddGraphSetCallback; always true for wave generators.
		std::atomic<bool> bGraphReady{ false };

		// Handle for the graph-set callback, unregistered in the destructor.
		FDelegateHandle GraphSetCallbackHandle;

		// Holds the most recent SetParameters payload when the MetaSound graph is not yet ready.
		// Applied and cleared once bGraphReady becomes true. Last-writer-wins.
		TSharedPtr<FGeneratorSourceParameterStore> DeferredParams;

		// Current volume as linear gain. Updated from the "Volume" parameter (interpreted as dB).
		// 0 dB = 1.0 linear (unity gain). Render thread only.
		float VolumeLinear = 1.0f;

		// Cached sample rate from the audio device.
		float SampleRate = 0.0f;

		// DSP processors applied in the signal chain after the inner generator.
		Audio::FBiquadFilter HighpassFilter;
		Audio::FBiquadFilter LowpassFilter;

		// Pitch shifting via resampling.
		TUniquePtr<Audio::FRuntimeResampler> Resampler;
		TArray<float> ResampleInputBuffer;
		bool bPitchShiftActive = false;

		// Fade-out envelope state. Render thread only.
		// FadeGainDelta > 0 means a fade is in progress; FadeGain <= 0 means it has completed.
		float FadeOutTimeSec = 0.0f;
		float FadeGain = 1.0f;
		float FadeGainDelta = 0.0f;

		// Non-owning pointer to the associated GeneratorSource. Set on the game thread
		//  at creation, nulled on the render thread when the generator is done.
		TWeakPtr<Audio::IAudioMixerGeneratorSource> Source;
	};

} // namespace UE::Subsonic
