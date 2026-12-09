// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Video/VideoDecoder.h"
#include "Video/CodecUtils/CodecUtilsAV1.h"

#define UE_API AVCODECSCORE_API

/*
 * Configuration settings for AV1 decoders.
 */
struct FVideoDecoderConfigAV1 : public FVideoDecoderConfig
{
	// Sequence headers arrive periodically and the reference slot sizes accumulate, so both persist between packets.
	UE::AVCodecCore::AV1::SequenceHeader_t		 SequenceHeader;
	UE::AVCodecCore::AV1::ReferenceFrameState_t	 ReferenceFrameState;

	FVideoDecoderConfigAV1(EAVPreset Preset = EAVPreset::Default)
		: FVideoDecoderConfig(Preset)
	{
	}

	UE_API FAVResult Parse(FVideoPacket const& Packet, UE::AVCodecCore::AV1::FrameHeader_t& OutHeader);

	UE_API virtual TOptional<uint8> ParseQP(FVideoPacket const& Packet) override;
};

DECLARE_TYPEID(FVideoDecoderConfigAV1, AVCODECSCORE_API);

#undef UE_API
