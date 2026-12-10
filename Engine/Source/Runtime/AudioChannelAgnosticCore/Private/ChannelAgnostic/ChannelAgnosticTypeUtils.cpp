// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.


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

	namespace ChannelAgnosticTypeUtilsPrivate
	{
		static constexpr uint32 Bit(const EAudioMixerChannel::Type InChannel)
		{
			return 1u << InChannel;
		}

		static constexpr uint32 FrontPair = Bit(EAudioMixerChannel::FrontLeft) | Bit(EAudioMixerChannel::FrontRight);
		static constexpr uint32 FrontAndCenter = FrontPair | Bit(EAudioMixerChannel::FrontCenter);
		static constexpr uint32 SidePair = Bit(EAudioMixerChannel::SideLeft) | Bit(EAudioMixerChannel::SideRight);
		static constexpr uint32 Lfe = Bit(EAudioMixerChannel::LowFrequency);
	}

	TOptional<uint32> FChannelAgnosticUtils::FindChannelMaskFromAudioMixerNumChannels(const int32 InNumChannels)
	{
		using namespace ChannelAgnosticTypeUtilsPrivate;

		// The WAV common masks put 4-6 channels on the back pair; the beds and the mixer use the side pair.
		switch (InNumChannels)
		{
			case 4: return FrontPair | SidePair;
			case 5: return FrontAndCenter | SidePair;
			case 6: return FrontAndCenter | Lfe | SidePair;
			default: return WavFormatUtils::NumChannelsToCommonChannelMask(InNumChannels);
		}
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

		// Transcoding an absent source would write zeros and stop the absence propagating.
		// A source still on another table reads as absent, so it leaves the destination absent too.
		if (InSource.IsFullyAbsent() || InSource.Table != InOutDestination.Table)
		{
			InOutDestination.Zero();
			return;
		}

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

	namespace ChannelAgnosticTypeUtilsPrivate
	{
		enum class EFormatGroup : uint8
		{
			Discrete,
			Soundfield,
			// Composites, and the registry's root.
			Other
		};

		// A visitor rather than casts, so a new family won't compile until it picks a group.
		struct FFormatGroupVisitor final : IChannelTypeVisitor
		{
			EFormatGroup Group = EFormatGroup::Other;

			virtual void Visit(const FDiscreteChannelTypeFamily&) override
			{
				Group = EFormatGroup::Discrete;
			}

			virtual void Visit(const FSoundfieldChannelTypeFamily&) override
			{
				Group = EFormatGroup::Soundfield;
			}

			virtual void Visit(const FCompositeChannelTypeFamily&) override
			{
				Group = EFormatGroup::Other;
			}
		};

		static EFormatGroup GetFormatGroup(const FChannelTypeFamily& InFormat)
		{
			FFormatGroupVisitor Visitor;
			// The root is a plain FChannelTypeFamily, which has no visitor case.
			if (InFormat.GetParent() != nullptr)
			{
				InFormat.Accept(Visitor);
			}
			return Visitor.Group;
		}
	}

	TArray<FPropertyTextFName> FChannelAgnosticUtils::MakeFormatOptions(TFunctionRef<bool(const FChannelTypeFamily&)> InFilter)
	{
		using namespace ChannelAgnosticTypeUtilsPrivate;

		TArray<TSharedRef<const FChannelTypeFamily>> Formats = GetChannelRegistry().GetAllChannelFormats();
		Formats.RemoveAll([&InFilter](const TSharedRef<const FChannelTypeFamily>& Format)
		{
#if WITH_EDITORONLY_DATA
			if (Format->IsHiddenInEditor())
			{
				return true;
			}
#endif // WITH_EDITORONLY_DATA
			return !InFilter(*Format);
		});

		Formats.Sort([](const TSharedRef<const FChannelTypeFamily>& A, const TSharedRef<const FChannelTypeFamily>& B)
		{
			const EFormatGroup GroupA = GetFormatGroup(*A);
			const EFormatGroup GroupB = GetFormatGroup(*B);
			if (GroupA != GroupB)
			{
				return GroupA < GroupB;
			}
			if (A->NumChannels() != B->NumChannels())
			{
				return A->NumChannels() < B->NumChannels();
			}
			return A->GetName().LexicalLess(B->GetName());
		});

		TArray<FPropertyTextFName> Options;
		Options.Reserve(Formats.Num());
		for (const TSharedRef<const FChannelTypeFamily>& Format : Formats)
		{
			// The count lives in the label rather than the schema, so type names stay as saved assets know them. Abstract formats stand
			// for several counts, and a composite's count is a placeholder.
			const FText DisplayName = !Format->IsAbstract() && Format->NumChannels() > 0 && GetFormatGroup(*Format) != EFormatGroup::Other
				? FText::Format(NSLOCTEXT("ChannelAgnosticTypeUtils", "FormatOptionWithChannelCount", "{0} ({1})"), Format->GetFriendlyName(), FText::AsNumber(Format->NumChannels()))
				: Format->GetFriendlyName();
			Options.Add({ .ValueString = Format->GetName(), .DisplayName = DisplayName });
		}
		return Options;
	}

}