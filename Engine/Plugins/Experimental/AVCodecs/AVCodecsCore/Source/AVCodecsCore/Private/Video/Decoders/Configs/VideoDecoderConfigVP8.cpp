// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Video/Decoders/Configs/VideoDecoderConfigVP8.h"

#include "AVUtility.h"

REGISTER_TYPEID(FVideoDecoderConfigVP8);

FAVResult FVideoDecoderConfigVP8::Parse(FVideoPacket const& Packet, UE::AVCodecCore::VP8::Header_t& OutHeader)
{
	using namespace UE::AVCodecCore::VP8;

	return ParseHeader(Packet.DataPtr.Get(), Packet.DataSize, OutHeader);
}

TOptional<uint8> FVideoDecoderConfigVP8::ParseQP(FVideoPacket const& Packet)
{
	using namespace UE::AVCodecCore::VP8;

	Header_t Header;
	if (Parse(Packet, Header).IsNotSuccess() || !Header.bHasQuantIndices)
	{
		return {};
	}

	// Range 0-127. The per-plane deltas that follow it are not folded in.
	return Header.y_ac_qi;
}
