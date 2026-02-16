// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "AudioDecompress.h"
#include "HAL/LowLevelMemTracker.h"
#include "UObject/PerPlatformProperties.h"

LLM_DECLARE_TAG_API(Audio_SoundWaveDecodeCache, ENGINE_API);

class FSoundWaveProxy;
class ICompressedAudioInfo;

/**
 * A sound wave proxy decode cache. 
 * Supports caching sound wave proxy decoding to prevent decoding the exact same audio multiple times.
 * Useful to significantly reduce CPU usage when decoding short-duration or oft-repeated audio files. 
 */
namespace SoundWaveProxyDecodeCache
{
	using FSoundWaveProxyRef = TSharedRef<FSoundWaveProxy, ESPMode::ThreadSafe>;

	/**
	* Queries if the decode cache is enabled.
	*/
	bool ENGINE_API IsEnabled();

	/**
	* Used to create an ICompressedAudioInfo instance (a decoder) that will interact with the decode cache.
	* @param InSoundWaveProxy The sound wave proxy object to use for the decoder. Defines the sound we want to actually decode.
	* @return A new ICompressedAudioInfo unique ptr that serves as a decoder for the sound wave proxy.
	*/
	TUniquePtr<ICompressedAudioInfo> CreateDecoderInstance(const FSoundWaveProxyRef& InSoundWaveProxy);
};
