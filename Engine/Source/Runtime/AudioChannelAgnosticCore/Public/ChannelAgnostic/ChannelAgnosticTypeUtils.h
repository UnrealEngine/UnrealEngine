// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ChannelAgnostic/ChannelAgnosticTranscoding.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "TypeFamily/ChannelTypeFamily.h"
#include "UObject/PropertyText.h"

#define UE_API AUDIOCHANNELAGNOSTICCORE_API

namespace Audio
{
	class FDiscreteChannelTypeFamily;
	class IChannelTypeRegistry;
	class FChannelAgnosticType;

	class FChannelAgnosticUtils
	{
	public:
		/**
		 * Attempts to match a ChannelCount to a ChannelMask, for compatibility with existing AudioMixer layouts.
		 * Quad and 5.x get the side pair, as the mixer lays them out, not the WAV common back pair.
		 * @return ChannelBitMask (Matching AudioMixerChannels enum shifted into a bitmask)
		 */
		UE_EXPERIMENTAL(5.8,"AudioChannelAgnosticCore is experimental and in flux")		
		UE_API static TOptional<uint32> FindChannelMaskFromAudioMixerNumChannels(const int32 InNumChannels);
		
		UE_EXPERIMENTAL(5.8,"AudioChannelAgnosticCore is experimental and in flux")
		UE_API static bool ChannelIdToShortMixerChannels(const TArray<FName>& InIds, TArray<ESpeakerShortNames>& OutShortNames);
				
		UE_EXPERIMENTAL(5.8,"AudioChannelAgnosticCore is experimental and in flux")
		static UE_API void Interleave(const FChannelAgnosticType& In, TArrayView<float> Out);

		UE_EXPERIMENTAL(6.0,"AudioChannelAgnosticCore is experimental and in flux")
		static UE_API void Transcode(const ChannelAgnosticTranscoder::FTranscoder& InTranscoder, const FChannelAgnosticType& InSource, FChannelAgnosticType& InOutDestination);

		/**
		 * Finds a discrete channel type family matching the given number of channels,
		 * using the standard AudioMixer channel layouts.
		 * @return Discrete channel type family, or null if no match found.
		 */
		UE_EXPERIMENTAL(5.8,"AudioChannelAgnosticCore is experimental and in flux")
		UE_API static TSharedPtr<const FDiscreteChannelTypeFamily> FindDiscreteFormatFromNumChannels(const int32 InNumChannels);

		// Dropdown options without hidden formats, grouped discrete then soundfield then the rest and sorted by channel count, so like layouts sit together.
		UE_EXPERIMENTAL(6.0,"AudioChannelAgnosticCore is experimental and in flux")
		UE_API static TArray<FPropertyTextFName> MakeFormatOptions(TFunctionRef<bool(const FChannelTypeFamily&)> InFilter);
	};
}

#undef UE_API
