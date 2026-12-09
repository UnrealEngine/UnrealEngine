// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IElectraDecoder.h"

/**
 * Video codecs the common Android video decoder handles.
 *
 * NOTE: Keep in sync with the VideoCodec_* constants in ElectraDecoderVideoCapabilities.java !!
 */
enum class EElectraAndroidVideoCodec : int32
{
	Undefined = 0,
	AVC = 1,
	HEVC = 2,
	VP8 = 3,
	VP9 = 4,
	AV1 = 5
};


class IElectraVideoDecoderCommon_Android : public IElectraDecoder
{
public:
	struct FSupportedConfiguration
	{
		FSupportedConfiguration(int32 InProfile, int32 InLevel, int32 InFramesPerSecond, int64 InLumaSamplesPerFrame)
			: Profile(InProfile), Level(InLevel), FramesPerSecond(InFramesPerSecond), LumaSamplesPerFrame(InLumaSamplesPerFrame)
		{}

		int32 Profile = -1;
		uint32 Level = 0;
		uint32 FramesPerSecond = 0;
		int64 LumaSamplesPerFrame = 0;
	};
	static void PlatformGetSupportedConfigurations(TArray<FSupportedConfiguration>& OutSupportedConfigurations, uint32 InCodec4CC);

	static EElectraAndroidVideoCodec GetCodecFrom4CC(uint32 InCodec4CC);

	static void GetConfigurationOptions(TMap<FString, FVariant>& OutOptions);
	static TSharedPtr<IElectraDecoder, ESPMode::ThreadSafe> Create(const Electra::FCodecTypeFormat& InCodecFormat, const TMap<FString, FVariant>& InAdditionalOptions);

	virtual ~IElectraVideoDecoderCommon_Android() = default;
};
