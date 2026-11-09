// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AudioMixerChannel.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"

#define UE_API SIGNALPROCESSING_API

namespace Audio::ChannelUtils
{	
	/** Helper function to get the channel map type at the given index. */
	UE_API bool GetChannelTypeAtIndex(const int32 Index, EAudioMixerChannel::Type& OutType);
	
	/** Helper function to get the channel weight given a channel type. */
	UE_API float GetChannelWeight(EAudioMixerChannel::Type InType);

	/** GetChannelWeight for each channel of a layout. */
	UE_API TArray<float> GetChannelWeights(TConstArrayView<EAudioMixerChannel::Type> InTypes);
} // namespace Audio::ChannelUtils

#undef UE_API
