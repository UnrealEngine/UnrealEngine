// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "Containers/Array.h"
#include "Misc/Optional.h"
#include "Audio.h"

#define UE_API INTERCHANGEIMPORT_API

namespace UE::Interchange
{
	struct FSoundWaveFactoryInfo
	{
		int32 ChannelCount = 0;
		int32 SizeOfSample = 0;
		int32 NumSamples = 0;
		int32 NumFrames = 0;
		int32 SamplesPerSec = 0;
		int32 SampleDataOffset = -1;
		// The source file's WAV channel mask; WaveModInfo's comes from the converted copy when the file needed converting.
		TOptional<uint32> ChannelMask;
	};

	struct FInterchangeAudioPayloadData
	{
		FSoundWaveFactoryInfo FactoryInfo;
		FWaveModInfo WaveModInfo;
		TArray<uint8> Buffer;
	};
}

struct FInterchangeAudioPayloadDataUtils
{
public:
	static UE_API TOptional<UE::Interchange::FInterchangeAudioPayloadData> GetAudioPayloadFromSourceFileKey(const FString& PayloadSourceFileKey);
};

#undef UE_API