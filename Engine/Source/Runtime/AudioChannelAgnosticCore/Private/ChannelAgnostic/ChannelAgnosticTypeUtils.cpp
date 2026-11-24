// Copyright Epic Games, Inc. All Rights Reserved.


#include "ChannelAgnostic/ChannelAgnosticTypeUtils.h"

#include "Algo/Transform.h"
#include "AudioMixerChannel.h"
#include "ChannelAgnostic/ChannelAgnosticType.h"
#include "DSP/FloatArrayMath.h"
#include "DSP/WavFormatUtils.h"

namespace Audio
{
	// TODO: MOVE to DSP.
	static void Interleave(const TArrayView<const float> InMultiMono, const int32 InNumChannels, const TArrayView<float> OutInterleaved)
	{
		check(InNumChannels > 0);
		checkSlow(InMultiMono.Num() <= OutInterleaved.Num());

		float* Dst = OutInterleaved.GetData();
		const float* Src = InMultiMono.GetData();
		const int32 NumFrames = InMultiMono.Num() / InNumChannels;
		checkSlow(InMultiMono.Num() % InNumChannels == 0);
					
		for(int32 Frame = 0; Frame < NumFrames; ++Frame)
		{
			for (int32 Channel = 0; Channel < InNumChannels; ++Channel)
			{
				*Dst++ = Src[NumFrames * Channel + Frame];
			}
		}
	}

	TOptional<uint32> FChannelAgnosticUtils::FindChannelMaskFromAudioMixerNumChannels(const int32 InNumChannels)
	{
		TOptional<uint32> Mask = WavFormatUtils::NumChannelsToCommonChannelMask(InNumChannels);

		// CAT's quad and 5.x beds use the side pair (ITU); the common WAV masks use the back pair.
		if (Mask.IsSet() && InNumChannels >= 4 && InNumChannels <= 6)
		{
			const uint32 BackPair = (1u << EAudioMixerChannel::BackLeft) | (1u << EAudioMixerChannel::BackRight);
			const uint32 SidePair = (1u << EAudioMixerChannel::SideLeft) | (1u << EAudioMixerChannel::SideRight);
			if ((*Mask & BackPair) == BackPair)
			{
				Mask = (*Mask & ~BackPair) | SidePair;
			}
		}
		return Mask;
	}

	bool FChannelAgnosticUtils::ChannelIdToShortMixerChannels(const TArray<FName>& InIds, TArray<ESpeakerShortNames>& OutShortNames)
	{
		bool bResult = true;
		OutShortNames.Reset();
		Algo::Transform(InIds, OutShortNames, [&bResult](const FName InName) -> ESpeakerShortNames 
		{
			if (TOptional<ESpeakerShortNames> Enum = NameToShortSpeakerName(InName); Enum.IsSet())
			{
				return *Enum;
			}
			bResult = false;
			return ESpeakerShortNames::Unknown;
		});
		return bResult;	
	}
	

	void FChannelAgnosticUtils::Interleave(const FChannelAgnosticType& In, const TArrayView<float> Out)
	{
		TArray<TArrayView<const float>, TInlineAllocator<MaxStackMultiMonoChannels>> Channels;
		In.GatherChannelViews(Channels);

		ArraySparseInterleave(Channels, In.NumFrames(), Out);
	}

	void FChannelAgnosticUtils::Transcode(const ChannelAgnosticTranscoder::FTranscoder& InTranscoder, const FChannelAgnosticType& InSource, FChannelAgnosticType& InOutDestination)
	{
		if (InOutDestination.Table == nullptr)
		{
			return;
		}

		// A source still on another table reads as absent in the transcoders, so only the destination's table matters.

		TStackAudioBufferHandles<> SourceHandles;
		TStackAudioBufferWriteHandles<> DestinationHandles;
		InSource.GatherHandlesForRead(SourceHandles);
		InOutDestination.GatherHandlesForWrite(DestinationHandles);

		const ChannelAgnosticTranscoder::FTranscodeParams Params
		{
			SourceHandles,
			DestinationHandles,
			*InOutDestination.Table,
			InOutDestination.NumFrames()
		};

		InTranscoder(Params);
	}

	TSharedPtr<const FDiscreteChannelTypeFamily> FChannelAgnosticUtils::FindDiscreteFormatFromNumChannels(const int32 InNumChannels)
	{
		const TOptional<uint32> Mask = FindChannelMaskFromAudioMixerNumChannels(InNumChannels);
		if (!Mask.IsSet())
		{
			return {};
		}
		return GetChannelRegistry().FindDiscreteChannelFromBitMask(*Mask);
	}

}