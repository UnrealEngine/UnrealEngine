// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

// gRPC length-prefixed message framing (Appendix C of the plan). Each message on the wire is:
//   [1 byte compressed flag][4 bytes big-endian uint32 length][N bytes serialized protobuf]
// The CALL LAYER owns framing: it EncodeFrame's outbound payloads before handing them to the
// transport, and feeds inbound raw HTTP/2 DATA bytes through FGrpcFrameReader to recover whole
// messages. The transport itself is framing-agnostic.
namespace UE::Grpc
{
	// 1 flag byte + 4 length bytes.
	static constexpr int32 GrpcFrameHeaderSize = 5;

	// Appends [flag][BE len][payload] to OutFrame (does NOT clear OutFrame first).
	GRPCCORE_API void EncodeFrame(TArrayView<const uint8> Payload, bool bCompressed, TArray<uint8>& OutFrame);

	// Appends Value as 4 big-endian bytes to Out.
	GRPCCORE_API void WriteBigEndianUint32(uint32 Value, TArray<uint8>& Out);

	// Reads 4 big-endian bytes from Data (caller guarantees >= 4 readable bytes).
	GRPCCORE_API uint32 ReadBigEndianUint32(const uint8* Data);

// Why an FGrpcFrameReader stopped decoding (sticky until Reset).
enum class EGrpcFrameReaderError : uint8
{
	None            = 0,
	// The peer announced a message longer than the reader's maximum (calls map this to RESOURCE_EXHAUSTED).
	MessageTooLarge = 1,
	// Invalid frame header: an undefined compressed-flag value (calls map this to INTERNAL). A length that
	// overflows int32 indexing counts as MessageTooLarge.
	Malformed       = 2,
};

// A single decoded gRPC frame.
struct FGrpcFrame
{
	bool bCompressed = false;
	TArray<uint8> Payload;
};

// Incremental frame decoder. Accepts arbitrary byte chunks (Append) and yields whole frames
// (NextFrame), correctly handling frames that span multiple reads and multiple frames in one read.
class FGrpcFrameReader
{
public:
	// Default inbound message size cap (4 MiB, matching grpc-core's default). A peer advertising a
	// larger frame length is rejected (HasError() set) instead of buffering toward it, bounding memory.
	static constexpr int32 DefaultMaxReceiveMessageSize = 4 * 1024 * 1024;

	FGrpcFrameReader() = default;
	explicit FGrpcFrameReader(int32 InMaxReceiveMessageSize) : MaxReceiveMessageSize(InMaxReceiveMessageSize) {}

	// Sets the maximum accepted payload length. <= 0 disables the cap (only the int32 overflow guard
	// remains). Takes effect on the next NextFrame().
	void SetMaxReceiveMessageSize(int32 InMaxReceiveMessageSize) { MaxReceiveMessageSize = InMaxReceiveMessageSize; }

	// Appends raw DATA bytes to the internal buffer. A no-op once the reader has an error: nothing more is
	// buffered (the buffer was released when the error was detected).
	GRPCCORE_API void Append(TArrayView<const uint8> Bytes);

	// If a complete frame is buffered, fills OutFrame, advances past it, and returns true. Otherwise
	// returns false (more bytes needed, or a decode error occurred — check HasError()).
	GRPCCORE_API bool NextFrame(FGrpcFrame& OutFrame);

	bool HasError() const { return bError; }

	// The reason HasError() is set (None while there is no error).
	EGrpcFrameReaderError GetError() const { return Error; }

	// Number of buffered bytes not yet consumed by NextFrame.
	int32 NumBufferedBytes() const { return Buffer.Num() - ReadPos; }

	// Clears all buffered state and the error.
	GRPCCORE_API void Reset();

private:
	// Reclaims already-consumed bytes from the front of Buffer when it grows large, to bound memory.
	GRPCCORE_API void Compact();

	// Sets the sticky error and releases the buffered bytes (no growth after an error).
	void Fail(EGrpcFrameReaderError InError);

	TArray<uint8> Buffer;
	int32 ReadPos = 0;
	bool bError = false;
	EGrpcFrameReaderError Error = EGrpcFrameReaderError::None;
	int32 MaxReceiveMessageSize = DefaultMaxReceiveMessageSize;
};
}
