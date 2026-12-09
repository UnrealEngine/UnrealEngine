// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Video/VideoDecoder.h"
#include "Video/CodecUtils/CodecUtilsVP8.h"

#define UE_API AVCODECSCORE_API

/*
 * Configuration settings for VP8 decoders.
 */
struct FVideoDecoderConfigVP8 : public FVideoDecoderConfig
{
	int32 NumberOfCores = 0;

	FVideoDecoderConfigVP8(EAVPreset Preset = EAVPreset::Default)
		: FVideoDecoderConfig(Preset)
	{
	}

	UE_API FAVResult Parse(FVideoPacket const& Packet, UE::AVCodecCore::VP8::Header_t& OutHeader);

	UE_API virtual TOptional<uint8> ParseQP(FVideoPacket const& Packet) override;
};

DECLARE_TYPEID(FVideoDecoderConfigVP8, AVCODECSCORE_API);

#undef UE_API
