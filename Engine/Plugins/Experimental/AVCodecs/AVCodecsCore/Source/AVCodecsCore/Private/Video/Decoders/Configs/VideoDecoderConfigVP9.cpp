// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Video/Decoders/Configs/VideoDecoderConfigVP9.h"

#include "AVUtility.h"

REGISTER_TYPEID(FVideoDecoderConfigVP9);

FAVResult FVideoDecoderConfigVP9::Parse(FVideoPacket const& Packet, UE::AVCodecCore::VP9::Header_t& OutHeader)
{
	using namespace UE::AVCodecCore::VP9;

	FBitstreamReader BitStream(Packet.DataPtr.Get(), Packet.DataSize);
	return ParseHeader(BitStream, OutHeader);
}

TOptional<uint8> FVideoDecoderConfigVP9::ParseQP(FVideoPacket const& Packet)
{
	using namespace UE::AVCodecCore::VP9;

	Header_t Header;
	if (Parse(Packet, Header).IsNotSuccess() || !Header.bHasQuantizationParams)
	{
		return {};
	}

	// Range 0-255. The per-plane delta_q values are not folded in.
	return static_cast<uint8>(Header.base_q_idx);
}
