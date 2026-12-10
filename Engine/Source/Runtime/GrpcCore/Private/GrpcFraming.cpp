// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GrpcCore/GrpcFraming.h"

namespace UE::Grpc
{
	void WriteBigEndianUint32(uint32 Value, TArray<uint8>& Out)
	{
		Out.Add(static_cast<uint8>((Value >> 24) & 0xFF));
		Out.Add(static_cast<uint8>((Value >> 16) & 0xFF));
		Out.Add(static_cast<uint8>((Value >> 8) & 0xFF));
		Out.Add(static_cast<uint8>(Value & 0xFF));
	}

	uint32 ReadBigEndianUint32(const uint8* Data)
	{
		return (static_cast<uint32>(Data[0]) << 24)
			 | (static_cast<uint32>(Data[1]) << 16)
			 | (static_cast<uint32>(Data[2]) << 8)
			 | (static_cast<uint32>(Data[3]));
	}

	void EncodeFrame(TArrayView<const uint8> Payload, bool bCompressed, TArray<uint8>& OutFrame)
	{
		OutFrame.Reserve(OutFrame.Num() + GrpcFrameHeaderSize + Payload.Num());
		OutFrame.Add(bCompressed ? 1 : 0);
		WriteBigEndianUint32(static_cast<uint32>(Payload.Num()), OutFrame);
		OutFrame.Append(Payload.GetData(), Payload.Num());
	}

void FGrpcFrameReader::Append(TArrayView<const uint8> Bytes)
{
	if (bError)
	{
		return; // the stream is being failed: never buffer toward a rejected frame
	}
	Buffer.Append(Bytes.GetData(), Bytes.Num());
}

void FGrpcFrameReader::Fail(EGrpcFrameReaderError InError)
{
	bError = true;
	Error = InError;
	Buffer.Empty();
	ReadPos = 0;
}

bool FGrpcFrameReader::NextFrame(FGrpcFrame& OutFrame)
{
	if (bError)
	{
		return false;
	}

	const int32 Available = Buffer.Num() - ReadPos;
	if (Available < UE::Grpc::GrpcFrameHeaderSize)
	{
		return false; // not even a header yet
	}

	const uint8* Header = Buffer.GetData() + ReadPos;
	const uint8 CompressedFlag = Header[0];
	if (CompressedFlag != 0 && CompressedFlag != 1)
	{
		// Only the two defined flag values are valid; anything else is a malformed frame.
		Fail(EGrpcFrameReaderError::Malformed);
		return false;
	}

	const uint32 PayloadLen = UE::Grpc::ReadBigEndianUint32(Header + 1);

	// Guard against a length that, combined with the header, would overflow int32 indexing.
	if (PayloadLen > static_cast<uint32>(MAX_int32 - UE::Grpc::GrpcFrameHeaderSize))
	{
		Fail(EGrpcFrameReaderError::MessageTooLarge); // cannot be buffered at all
		return false;
	}

	// Reject oversized messages up front (before buffering toward them) to bound memory against a
	// malicious/buggy peer advertising a huge length. <= 0 disables the cap.
	if (MaxReceiveMessageSize > 0 && PayloadLen > static_cast<uint32>(MaxReceiveMessageSize))
	{
		Fail(EGrpcFrameReaderError::MessageTooLarge);
		return false;
	}

	const int32 TotalFrameSize = UE::Grpc::GrpcFrameHeaderSize + static_cast<int32>(PayloadLen);
	if (Available < TotalFrameSize)
	{
		return false; // payload not fully arrived yet
	}

	OutFrame.bCompressed = (CompressedFlag == 1);
	OutFrame.Payload.Reset(static_cast<int32>(PayloadLen));
	if (PayloadLen > 0)
	{
		OutFrame.Payload.Append(Header + UE::Grpc::GrpcFrameHeaderSize, static_cast<int32>(PayloadLen));
	}

	ReadPos += TotalFrameSize;
	Compact();
	return true;
}

void FGrpcFrameReader::Reset()
{
	Buffer.Reset();
	ReadPos = 0;
	bError = false;
	Error = EGrpcFrameReaderError::None;
}

void FGrpcFrameReader::Compact()
{
	// Drop consumed bytes once enough have accumulated to make the memmove worthwhile, or once the
	// whole buffer has been consumed.
	const int32 Remaining = Buffer.Num() - ReadPos;
	if (Remaining == 0)
	{
		Buffer.Reset();
		ReadPos = 0;
	}
	else if (ReadPos >= 4096 && ReadPos >= Remaining)
	{
		Buffer.RemoveAt(0, ReadPos, EAllowShrinking::No);
		ReadPos = 0;
	}
}
}
