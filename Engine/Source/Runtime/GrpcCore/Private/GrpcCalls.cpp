// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GrpcCore/GrpcCalls.h"
#include "HAL/PlatformTime.h"
#include "ProtoCore/ProtoMessage.h"

namespace UE::Grpc::Private
{
	bool SerializeAndFrame(const FProtoMessage& Message, bool bCompress, TArray<uint8>& OutFramed)
	{
		// One allocation: reserve header + payload, serialize the payload after the 5-byte header, then
		// fill in the header (same bytes as EncodeFrame).
		OutFramed.Reset();
		OutFramed.Reserve(UE::Grpc::GrpcFrameHeaderSize + Message.GetSerializedSize());
		OutFramed.AddZeroed(UE::Grpc::GrpcFrameHeaderSize);
		FProtoWriter Writer(OutFramed);
		if (!Message.SerializeTo(Writer))
		{
			OutFramed.Reset();
			return false;
		}

		const uint32 PayloadSize = static_cast<uint32>(OutFramed.Num() - UE::Grpc::GrpcFrameHeaderSize);
		// bCompress is reserved: no compression codec is wired up and no grpc-encoding header is sent, so the
		// payload is identity-encoded and the compressed flag is always 0 (a 1 would make the peer reject it).
		(void)bCompress;
		OutFramed[0] = 0;
		OutFramed[1] = static_cast<uint8>((PayloadSize >> 24) & 0xFF);
		OutFramed[2] = static_cast<uint8>((PayloadSize >> 16) & 0xFF);
		OutFramed[3] = static_cast<uint8>((PayloadSize >> 8) & 0xFF);
		OutFramed[4] = static_cast<uint8>(PayloadSize & 0xFF);
		return true;
	}

	FGrpcError MakeParseError()
	{
		return FGrpcError(EGrpcStatus::Internal, TEXT("failed to parse response"));
	}

	FGrpcError MakeFrameReaderError(const FGrpcFrameReader& Reader)
	{
		if (Reader.GetError() == EGrpcFrameReaderError::MessageTooLarge)
		{
			return FGrpcError(EGrpcStatus::ResourceExhausted, TEXT("received message larger than the maximum receive message size"));
		}
		return FGrpcError(EGrpcStatus::Internal, TEXT("malformed gRPC message frame"));
	}

	FGrpcError MakeCompressedMessageError()
	{
		return FGrpcError(EGrpcStatus::Internal, TEXT("compressed message received without grpc-encoding"));
	}

	FGrpcError MakeIncompleteMessageError()
	{
		return FGrpcError(EGrpcStatus::Internal, TEXT("stream ended with an incomplete message"));
	}

	FGrpcError MakeDeadlineExceededError()
	{
		return FGrpcError(EGrpcStatus::DeadlineExceeded, TEXT("deadline exceeded"));
	}

	bool ApplyElapsedToDeadline(FGrpcCallOptions& Options, double InvokedAtSeconds)
	{
		if (!Options.Deadline.IsSet())
		{
			return true;
		}
		const double ElapsedSeconds = FMath::Max(0.0, FPlatformTime::Seconds() - InvokedAtSeconds);
		const FTimespan Remaining = Options.Deadline.GetValue() - FTimespan::FromSeconds(ElapsedSeconds);
		if (Remaining <= FTimespan::Zero())
		{
			return false;
		}
		Options.Deadline = Remaining;
		return true;
	}
}
