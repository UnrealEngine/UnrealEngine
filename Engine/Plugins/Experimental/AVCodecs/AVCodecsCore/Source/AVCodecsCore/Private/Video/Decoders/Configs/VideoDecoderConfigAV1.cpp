// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Video/Decoders/Configs/VideoDecoderConfigAV1.h"

#include "AVUtility.h"

REGISTER_TYPEID(FVideoDecoderConfigAV1);

FAVResult FVideoDecoderConfigAV1::Parse(FVideoPacket const& Packet, UE::AVCodecCore::AV1::FrameHeader_t& OutHeader)
{
	using namespace UE::AVCodecCore::AV1;

	return ParseTemporalUnit(Packet.DataPtr.Get(), Packet.DataSize, SequenceHeader, ReferenceFrameState, OutHeader);
}

TOptional<uint8> FVideoDecoderConfigAV1::ParseQP(FVideoPacket const& Packet)
{
	using namespace UE::AVCodecCore::AV1;

	FrameHeader_t Header;
	if (Parse(Packet, Header).IsNotSuccess() || !Header.bHasQuantizationParams)
	{
		return {};
	}

	// Range 0-255. The per-plane delta_q values that follow it are not folded in.
	return Header.base_q_idx;
}
