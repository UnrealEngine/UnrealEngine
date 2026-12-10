// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TypeFamily/SpeakerShortNames.h"

#include "Misc/AssertionMacros.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SpeakerShortNames)

namespace Audio::SpeakerShortNamesPrivate
{
	#define SPEAKER_ENTRY(X) X,
	#define SPEAKER_NAME(X) &TEXT(#X)[SpeakerPrefixLength],
	constexpr int32 SpeakerPrefixLength = UE_ARRAY_COUNT(TEXT("ESpeakerShortNames::")) - 1;
	constexpr ESpeakerShortNames AllEntries[] = { FOREACH_ENUM_ESPEAKERSHORTNAMES(SPEAKER_ENTRY) };
	constexpr const TCHAR* AllNames[] = { FOREACH_ENUM_ESPEAKERSHORTNAMES(SPEAKER_NAME) };
	#undef SPEAKER_NAME
	#undef SPEAKER_ENTRY

	constexpr int32 NumSpeakers = EAudioMixerChannel::Unknown;

	constexpr bool AreSpeakersInMaskOrderThenSentinels()
	{
		for (int32 Index = 0; Index < NumSpeakers; ++Index)
		{
			if (static_cast<int32>(AllEntries[Index]) != Index)
			{
				return false;
			}
		}
		return AllEntries[NumSpeakers] == ESpeakerShortNames::NumChannels
			&& AllEntries[NumSpeakers + 1] == ESpeakerShortNames::DefaultChannel
			&& AllEntries[NumSpeakers + 2] == ESpeakerShortNames::Unknown;
	}

	// The short names, EAudioMixerChannel and the WAV channel mask must name the same speakers in the same slots.
	static_assert(UE_ARRAY_COUNT(AllEntries) == NumSpeakers + 3, "One short name per EAudioMixerChannel speaker, plus the three sentinels");
	static_assert(AreSpeakersInMaskOrderThenSentinels(), "ESpeakerShortNames must list each speaker at its EAudioMixerChannel value, then the sentinels");

	bool IsSpeaker(const ESpeakerShortNames InSpeaker)
	{
		return static_cast<uint32>(InSpeaker) < static_cast<uint32>(NumSpeakers);
	}

	const TArray<FName>& GetSpeakerNames()
	{
		static const TArray<FName> Names = []()
		{
			TArray<FName> Result;
			Result.Reserve(NumSpeakers);
			for (int32 Index = 0; Index < NumSpeakers; ++Index)
			{
				Result.Emplace(AllNames[Index]);
			}
			return Result;
		}();
		return Names;
	}
}

const TCHAR* LexToString(const ESpeakerShortNames InSpeaker)
{
	using namespace Audio::SpeakerShortNamesPrivate;
	return IsSpeaker(InSpeaker) ? AllNames[static_cast<uint32>(InSpeaker)] : TEXT("Unknown");
}

FName LexToName(const ESpeakerShortNames InSpeaker)
{
	using namespace Audio::SpeakerShortNamesPrivate;
	if (!IsSpeaker(InSpeaker))
	{
		checkNoEntry();
		return {};
	}
	return GetSpeakerNames()[static_cast<uint32>(InSpeaker)];
}

TOptional<ESpeakerShortNames> NameToShortSpeakerName(const FName InName)
{
	using namespace Audio::SpeakerShortNamesPrivate;
	const int32 Index = GetSpeakerNames().IndexOfByKey(InName);
	if (Index == INDEX_NONE)
	{
		return {};
	}
	return static_cast<ESpeakerShortNames>(Index);
}

uint32 ShortNamesToChannelMask(const TArray<ESpeakerShortNames>& InChannels)
{
	uint32 ChannelMask = 0;
	for (const ESpeakerShortNames i : InChannels)
	{
		ChannelMask |= 1 << static_cast<uint32>(i);
	}
	return ChannelMask;
}
