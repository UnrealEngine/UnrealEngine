// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Analysis/MetasoundFrontendAnalyzerFactory.h"
#include "Analysis/MetasoundFrontendVertexAnalyzer.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "DSP/EnvelopeFollower.h"
#include "HAL/Platform.h"
#include "MetasoundDataReference.h"
#include "MetasoundPrimitives.h"

#define UE_API METASOUNDFRONTEND_API

namespace Audio
{
	class FChannelTypeFamily;
}

namespace Metasound
{
	class FChannelAgnosticType;

	namespace Frontend
	{
		// Values published per channel by FVertexAnalyzerCatChannelState.
		// With au.AudioBuffer.UseTable off, a channel fed by an unconnected audio input is a copied row of zeros, so it reads as SilentBuffer.
		enum class ECatChannelState : int32
		{
			Absent = 0,			//< The channel has no buffer this block.
			SilentBuffer = 1,	//< The channel has a buffer and every sample in it is zero.
			Signal = 2			//< The channel has a buffer with at least one non-zero sample.
		};

		// Shared base for analyzers of CAT vertices, which attach to every CAT format.
		class FVertexAnalyzerCatBase : public FVertexAnalyzerBase
		{
		public:
			static UE_API const FName& GetDataType();

		protected:
			UE_API explicit FVertexAnalyzerCatBase(const FCreateAnalyzerParams& InParams);

			UE_API const FChannelAgnosticType& GetCat() const;

			// True on the first call and whenever the vertex's format differs from the previous call.
			// A true result also marks a publish pending.
			// Derived constructors call it once, so their state is sized before the first block.
			UE_API bool UpdateFormat(const FChannelAgnosticType& InCat);

			// Outputs allocate when pushed, so derived analyzers publish only after a format change or a changed value.
			void MarkPublishPending()
			{
				bIsPublishPending = true;
			}

			UE_API void PublishIfPending();

		private:
			const Audio::FChannelTypeFamily* Format = nullptr;
			int32 NumChannels = INDEX_NONE;

			bool bIsPublishPending = false;
		};

		// Per-channel RMS envelope of a CAT vertex, with an absent channel read as silence.
		// Values are linear amplitude, with 10 ms attack and release.
		// Publishes on the audio render thread on the first block, after a format change, and when a value changes.
		class FVertexAnalyzerCatEnvelopeFollower final : public FVertexAnalyzerCatBase
		{
		public:
			static UE_API const FName& GetAnalyzerName();

			struct FOutputs
			{
				// Float:Array with one envelope value per channel of the current format.
				static UE_API const FAnalyzerOutput& GetValues();
			};

			class FFactory final : public TVertexAnalyzerFactory<FVertexAnalyzerCatEnvelopeFollower>
			{
			public:
				UE_API virtual const TArray<FAnalyzerOutput>& GetAnalyzerOutputs() const override;
			};

			UE_API explicit FVertexAnalyzerCatEnvelopeFollower(const FCreateAnalyzerParams& InParams);
			virtual ~FVertexAnalyzerCatEnvelopeFollower() override = default;

			UE_API virtual void Execute() override;

		private:
			void InitForFormat(const FChannelAgnosticType& InCat);

			const float SampleRate;

			TArray<Audio::FEnvelopeFollower> Followers;
			TDataWriteReference<TArray<float>> EnvelopeValues;

			TArray<float> Silence;
		};

		// Format and speaker layout of a CAT vertex, published on the first block and whenever the format changes.
		// Publishes on the audio render thread.
		class FVertexAnalyzerCatFormat final : public FVertexAnalyzerCatBase
		{
		public:
			static UE_API const FName& GetAnalyzerName();

			struct FOutputs
			{
				// String with the concrete format name, e.g. Cat:Stereo2Dot0.
				static UE_API const FAnalyzerOutput& GetFormatName();

				// Int32 channel count of the format.
				static UE_API const FAnalyzerOutput& GetNumChannels();

				// String:Array with one label per channel, or the channel index where the format names none.
				static UE_API const FAnalyzerOutput& GetChannelLabels();
			};

			class FFactory final : public TVertexAnalyzerFactory<FVertexAnalyzerCatFormat>
			{
			public:
				UE_API virtual const TArray<FAnalyzerOutput>& GetAnalyzerOutputs() const override;
			};

			UE_API explicit FVertexAnalyzerCatFormat(const FCreateAnalyzerParams& InParams);
			virtual ~FVertexAnalyzerCatFormat() override = default;

			UE_API virtual void Execute() override;

		private:
			void InitForFormat(const FChannelAgnosticType& InCat);

			TDataWriteReference<FString> FormatName;
			TDataWriteReference<int32> NumChannelsOutput;
			TDataWriteReference<TArray<FString>> ChannelLabels;
		};

		// Per-channel ECatChannelState of a CAT vertex, for telling absent channels from silent buffers.
		// Publishes on the audio render thread on the first block, after a format change, and when a state changes.
		class FVertexAnalyzerCatChannelState final : public FVertexAnalyzerCatBase
		{
		public:
			static UE_API const FName& GetAnalyzerName();

			struct FOutputs
			{
				// Int32:Array with one ECatChannelState value per channel of the current format.
				static UE_API const FAnalyzerOutput& GetStates();
			};

			class FFactory final : public TVertexAnalyzerFactory<FVertexAnalyzerCatChannelState>
			{
			public:
				UE_API virtual const TArray<FAnalyzerOutput>& GetAnalyzerOutputs() const override;
			};

			UE_API explicit FVertexAnalyzerCatChannelState(const FCreateAnalyzerParams& InParams);
			virtual ~FVertexAnalyzerCatChannelState() override = default;

			UE_API virtual void Execute() override;

		private:
			void InitForFormat(const FChannelAgnosticType& InCat);

			TDataWriteReference<TArray<int32>> ChannelStates;
		};
	} // namespace Frontend
} // namespace Metasound

#undef UE_API
