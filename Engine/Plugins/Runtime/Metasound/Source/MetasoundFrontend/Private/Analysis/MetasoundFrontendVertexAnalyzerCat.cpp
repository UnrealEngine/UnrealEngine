// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Analysis/MetasoundFrontendVertexAnalyzerCat.h"

#include "DSP/FloatArrayMath.h"
#include "MetasoundChannelAgnosticType.h"
#include "MetasoundPrimitives.h"
#include "TypeFamily/ChannelTypeFamily.h"


namespace Metasound
{
	namespace Frontend
	{
		namespace VertexAnalyzerCatPrivate
		{
			// Matches FVertexAnalyzerEnvelopeFollower, so CAT and mono audio wires respond alike.
			Audio::FEnvelopeFollowerInitParams MakeFollowerParams(const float InSampleRate)
			{
				Audio::FEnvelopeFollowerInitParams Params;
				Params.Mode = Audio::EPeakMode::RootMeanSquared;
				Params.SampleRate = InSampleRate;
				Params.NumChannels = 1;
				Params.AttackTimeMsec = 10.0f;
				Params.ReleaseTimeMsec = 10.0f;

				return Params;
			}

			ECatChannelState GetChannelState(const TArrayView<const float> InChannel)
			{
				if (InChannel.IsEmpty())
				{
					return ECatChannelState::Absent;
				}
				else if (Audio::ArrayMaxAbsValue(InChannel) > 0.0f)
				{
					return ECatChannelState::Signal;
				}

				return ECatChannelState::SilentBuffer;
			}
		}

		const FName& FVertexAnalyzerCatBase::GetDataType()
		{
			return GetMetasoundDataTypeName<FChannelAgnosticType>();
		}

		FVertexAnalyzerCatBase::FVertexAnalyzerCatBase(const FCreateAnalyzerParams& InParams)
			: FVertexAnalyzerBase(InParams.AnalyzerAddress, InParams.VertexDataReference)
		{
		}

		const FChannelAgnosticType& FVertexAnalyzerCatBase::GetCat() const
		{
			return GetVertexData<FChannelAgnosticType>();
		}

		bool FVertexAnalyzerCatBase::UpdateFormat(const FChannelAgnosticType& InCat)
		{
			const Audio::FChannelTypeFamily* const CurrentFormat = &InCat.GetType();
			const int32 CurrentNumChannels = InCat.NumChannels();
			if (CurrentFormat == Format && CurrentNumChannels == NumChannels)
			{
				return false;
			}

			Format = CurrentFormat;
			NumChannels = CurrentNumChannels;
			MarkPublishPending();

			return true;
		}

		void FVertexAnalyzerCatBase::PublishIfPending()
		{
			if (bIsPublishPending)
			{
				bIsPublishPending = false;
				MarkOutputDirty();
			}
		}

		const FName& FVertexAnalyzerCatEnvelopeFollower::GetAnalyzerName()
		{
			static const FName AnalyzerName = "UE.Audio.Cat.EnvelopeFollower";

			return AnalyzerName;
		}

		const FAnalyzerOutput& FVertexAnalyzerCatEnvelopeFollower::FOutputs::GetValues()
		{
			static const FAnalyzerOutput Value = { "EnvelopeValues", GetMetasoundDataTypeName<TArray<float>>() };

			return Value;
		}

		const TArray<FAnalyzerOutput>& FVertexAnalyzerCatEnvelopeFollower::FFactory::GetAnalyzerOutputs() const
		{
			static const TArray<FAnalyzerOutput> Outputs { FOutputs::GetValues() };

			return Outputs;
		}

		FVertexAnalyzerCatEnvelopeFollower::FVertexAnalyzerCatEnvelopeFollower(const FCreateAnalyzerParams& InParams)
			: FVertexAnalyzerCatBase(InParams)
			, SampleRate(InParams.OperatorSettings.GetSampleRate())
			, EnvelopeValues(TDataWriteReference<TArray<float>>::CreateNew())
		{
			Silence.SetNumZeroed(InParams.OperatorSettings.GetNumFramesPerBlock());

			const FChannelAgnosticType& Cat = GetCat();
			UpdateFormat(Cat);
			InitForFormat(Cat);

			BindOutputData(FOutputs::GetValues().Name, InParams.OperatorSettings, TDataReadReference<TArray<float>>(EnvelopeValues));
		}

		void FVertexAnalyzerCatEnvelopeFollower::InitForFormat(const FChannelAgnosticType& InCat)
		{
			using namespace VertexAnalyzerCatPrivate;

			// One mono follower per channel reads each CAT row directly, with no interleaving copy.
			Followers.SetNum(InCat.NumChannels());
			for (Audio::FEnvelopeFollower& Follower : Followers)
			{
				Follower.Init(MakeFollowerParams(SampleRate));
			}
			EnvelopeValues->SetNumZeroed(InCat.NumChannels());
		}

		void FVertexAnalyzerCatEnvelopeFollower::Execute()
		{
			const FChannelAgnosticType& Cat = GetCat();
			if (UpdateFormat(Cat))
			{
				InitForFormat(Cat);
			}

			TArray<float>& Values = *EnvelopeValues;
			for (int32 Channel = 0; Channel < Followers.Num(); ++Channel)
			{
				const TArrayView<const float> Samples = Cat.GetChannel(Channel);

				// Feeding silence rather than skipping lets the envelope release when a channel goes absent.
				const TArrayView<const float> Input = Samples.IsEmpty() ? TArrayView<const float>(Silence).Left(Cat.NumFrames()) : Samples;
				Followers[Channel].ProcessAudio(Input.GetData(), Input.Num());

				float Envelope = Followers[Channel].GetEnvelopeValues().Last();
				if (!FMath::IsFinite(Envelope))
				{
					// One NaN or infinite sample keeps the follower's state non-finite, so it starts over from silence.
					Followers[Channel].Reset();
					Envelope = 0.0f;
				}

				// At or below the floor of Audio::ConvertToDecibels, an envelope publishes as 0, which ends the release tail.
				const float Value = Envelope <= UE_SMALL_NUMBER ? 0.0f : Envelope;
				if (Value != Values[Channel])
				{
					Values[Channel] = Value;
					MarkPublishPending();
				}
			}

			PublishIfPending();
		}

		const FName& FVertexAnalyzerCatFormat::GetAnalyzerName()
		{
			static const FName AnalyzerName = "UE.Audio.Cat.Format";

			return AnalyzerName;
		}

		const FAnalyzerOutput& FVertexAnalyzerCatFormat::FOutputs::GetFormatName()
		{
			static const FAnalyzerOutput Value = { "FormatName", GetMetasoundDataTypeName<FString>() };

			return Value;
		}

		const FAnalyzerOutput& FVertexAnalyzerCatFormat::FOutputs::GetNumChannels()
		{
			static const FAnalyzerOutput Value = { "NumChannels", GetMetasoundDataTypeName<int32>() };

			return Value;
		}

		const FAnalyzerOutput& FVertexAnalyzerCatFormat::FOutputs::GetChannelLabels()
		{
			static const FAnalyzerOutput Value = { "ChannelLabels", GetMetasoundDataTypeName<TArray<FString>>() };

			return Value;
		}

		const TArray<FAnalyzerOutput>& FVertexAnalyzerCatFormat::FFactory::GetAnalyzerOutputs() const
		{
			static const TArray<FAnalyzerOutput> Outputs { FOutputs::GetFormatName(), FOutputs::GetNumChannels(), FOutputs::GetChannelLabels() };

			return Outputs;
		}

		FVertexAnalyzerCatFormat::FVertexAnalyzerCatFormat(const FCreateAnalyzerParams& InParams)
			: FVertexAnalyzerCatBase(InParams)
			, FormatName(TDataWriteReference<FString>::CreateNew())
			, NumChannelsOutput(TDataWriteReference<int32>::CreateNew(0))
			, ChannelLabels(TDataWriteReference<TArray<FString>>::CreateNew())
		{
			const FChannelAgnosticType& Cat = GetCat();
			UpdateFormat(Cat);
			InitForFormat(Cat);

			BindOutputData(FOutputs::GetFormatName().Name, InParams.OperatorSettings, TDataReadReference<FString>(FormatName));
			BindOutputData(FOutputs::GetNumChannels().Name, InParams.OperatorSettings, TDataReadReference<int32>(NumChannelsOutput));
			BindOutputData(FOutputs::GetChannelLabels().Name, InParams.OperatorSettings, TDataReadReference<TArray<FString>>(ChannelLabels));
		}

		void FVertexAnalyzerCatFormat::InitForFormat(const FChannelAgnosticType& InCat)
		{
			const Audio::FChannelTypeFamily& TypeFamily = InCat.GetType();
			*FormatName = TypeFamily.GetName().ToString();
			*NumChannelsOutput = InCat.NumChannels();

			TArray<FString>& Labels = *ChannelLabels;
			Labels.Reset(InCat.NumChannels());
			for (int32 Channel = 0; Channel < InCat.NumChannels(); ++Channel)
			{
				const TOptional<Audio::FChannelTypeFamily::FChannelName> ChannelName = TypeFamily.GetChannelName(Channel);
				Labels.Add(ChannelName.IsSet() ? ChannelName->Name.ToString() : FString::FromInt(Channel));
			}
		}

		void FVertexAnalyzerCatFormat::Execute()
		{
			const FChannelAgnosticType& Cat = GetCat();
			if (UpdateFormat(Cat))
			{
				InitForFormat(Cat);
			}

			PublishIfPending();
		}

		const FName& FVertexAnalyzerCatChannelState::GetAnalyzerName()
		{
			static const FName AnalyzerName = "UE.Audio.Cat.ChannelState";

			return AnalyzerName;
		}

		const FAnalyzerOutput& FVertexAnalyzerCatChannelState::FOutputs::GetStates()
		{
			static const FAnalyzerOutput Value = { "ChannelStates", GetMetasoundDataTypeName<TArray<int32>>() };

			return Value;
		}

		const TArray<FAnalyzerOutput>& FVertexAnalyzerCatChannelState::FFactory::GetAnalyzerOutputs() const
		{
			static const TArray<FAnalyzerOutput> Outputs { FOutputs::GetStates() };

			return Outputs;
		}

		FVertexAnalyzerCatChannelState::FVertexAnalyzerCatChannelState(const FCreateAnalyzerParams& InParams)
			: FVertexAnalyzerCatBase(InParams)
			, ChannelStates(TDataWriteReference<TArray<int32>>::CreateNew())
		{
			const FChannelAgnosticType& Cat = GetCat();
			UpdateFormat(Cat);
			InitForFormat(Cat);

			BindOutputData(FOutputs::GetStates().Name, InParams.OperatorSettings, TDataReadReference<TArray<int32>>(ChannelStates));
		}

		void FVertexAnalyzerCatChannelState::InitForFormat(const FChannelAgnosticType& InCat)
		{
			ChannelStates->SetNumZeroed(InCat.NumChannels());
		}

		void FVertexAnalyzerCatChannelState::Execute()
		{
			using namespace VertexAnalyzerCatPrivate;

			const FChannelAgnosticType& Cat = GetCat();
			if (UpdateFormat(Cat))
			{
				InitForFormat(Cat);
			}

			TArray<int32>& States = *ChannelStates;
			for (int32 Channel = 0; Channel < States.Num(); ++Channel)
			{
				const int32 State = static_cast<int32>(GetChannelState(Cat.GetChannel(Channel)));
				if (State != States[Channel])
				{
					States[Channel] = State;
					MarkPublishPending();
				}
			}

			PublishIfPending();
		}
	} // namespace Frontend
} // namespace Metasound
