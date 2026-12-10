// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// gRPC length-prefixed message framing (Appendix C):
//   [1 byte compressed flag][4 bytes big-endian uint32 length][N bytes payload]
//
// These tests exercise the framing codec directly (EncodeFrame, the big-endian length
// helpers, and FGrpcFrameReader), covering the cases the call layer relies on: byte-exact
// header layout, multiple frames in one buffer, a single frame split across several Append()
// chunks (including a split mid-header), empty payloads, the compressed flag, and graceful
// handling of a partial (incomplete) trailing frame.

#include "CoreMinimal.h"
#include "TestHarness.h"

#include "GrpcCore/GrpcFraming.h"

#include <catch2/catch_test_macros.hpp>

using namespace UE::Grpc;

namespace
{
	TArray<uint8> Bytes(std::initializer_list<uint8> In)
	{
		TArray<uint8> A;
		A.Append(In.begin(), static_cast<int32>(In.size()));
		return A;
	}

	// Feed Frame's bytes to a reader one chunk at a time, splitting at ChunkSize.
	void AppendChunked(FGrpcFrameReader& Reader, const TArray<uint8>& All, int32 ChunkSize)
	{
		for (int32 Offset = 0; Offset < All.Num(); Offset += ChunkSize)
		{
			const int32 Count = FMath::Min(ChunkSize, All.Num() - Offset);
			Reader.Append(MakeArrayView(All.GetData() + Offset, Count));
		}
	}
}

TEST_CASE("GrpcCore::Framing::EncodeFrame layout matches the gRPC wire format", "[GrpcCore][Framing][MustPass]")
{
	const TArray<uint8> Payload = Bytes({ 0xDE, 0xAD, 0xBE, 0xEF });

	TArray<uint8> Frame;
	UE::Grpc::EncodeFrame(MakeArrayView(Payload.GetData(), Payload.Num()), /*bCompressed*/ false, Frame);

	REQUIRE(Frame.Num() == UE::Grpc::GrpcFrameHeaderSize + Payload.Num());
	CHECK(Frame[0] == 0x00);                // compressed flag = 0
	CHECK(Frame[1] == 0x00);                // big-endian length = 4
	CHECK(Frame[2] == 0x00);
	CHECK(Frame[3] == 0x00);
	CHECK(Frame[4] == 0x04);
	CHECK(Frame[5] == 0xDE);
	CHECK(Frame[6] == 0xAD);
	CHECK(Frame[7] == 0xBE);
	CHECK(Frame[8] == 0xEF);
}

TEST_CASE("GrpcCore::Framing::EncodeFrame appends without clearing OutFrame", "[GrpcCore][Framing][MustPass]")
{
	// EncodeFrame is documented to append, so two encodes into the same buffer concatenate.
	const TArray<uint8> A = Bytes({ 0x01 });
	const TArray<uint8> B = Bytes({ 0x02, 0x03 });

	TArray<uint8> Buffer;
	UE::Grpc::EncodeFrame(MakeArrayView(A.GetData(), A.Num()), false, Buffer);
	UE::Grpc::EncodeFrame(MakeArrayView(B.GetData(), B.Num()), false, Buffer);

	REQUIRE(Buffer.Num() == (UE::Grpc::GrpcFrameHeaderSize + 1) + (UE::Grpc::GrpcFrameHeaderSize + 2));

	FGrpcFrameReader Reader;
	Reader.Append(MakeArrayView(Buffer.GetData(), Buffer.Num()));

	FGrpcFrame F1;
	REQUIRE(Reader.NextFrame(F1));
	CHECK(F1.Payload == A);

	FGrpcFrame F2;
	REQUIRE(Reader.NextFrame(F2));
	CHECK(F2.Payload == B);

	FGrpcFrame F3;
	CHECK_FALSE(Reader.NextFrame(F3));
	CHECK_FALSE(Reader.HasError());
}

TEST_CASE("GrpcCore::Framing::BigEndian length round-trips", "[GrpcCore][Framing][MustPass]")
{
	const uint32 Values[] = { 0u, 1u, 4u, 255u, 256u, 0x01020304u, 0xFFFFFFFFu };
	for (uint32 V : Values)
	{
		TArray<uint8> Buf;
		UE::Grpc::WriteBigEndianUint32(V, Buf);
		REQUIRE(Buf.Num() == 4);
		CHECK(UE::Grpc::ReadBigEndianUint32(Buf.GetData()) == V);
	}

	// Spot-check the byte order is big-endian (most-significant byte first).
	TArray<uint8> Buf;
	UE::Grpc::WriteBigEndianUint32(0x01020304u, Buf);
	CHECK(Buf[0] == 0x01);
	CHECK(Buf[1] == 0x02);
	CHECK(Buf[2] == 0x03);
	CHECK(Buf[3] == 0x04);
}

TEST_CASE("GrpcCore::Framing::Reader decodes multiple frames from one buffer", "[GrpcCore][Framing][MustPass]")
{
	const TArray<uint8> P1 = Bytes({ 0x10, 0x11 });
	const TArray<uint8> P2 = Bytes({ 0x20 });
	const TArray<uint8> P3 = Bytes({ 0x30, 0x31, 0x32, 0x33 });

	TArray<uint8> Wire;
	UE::Grpc::EncodeFrame(MakeArrayView(P1.GetData(), P1.Num()), false, Wire);
	UE::Grpc::EncodeFrame(MakeArrayView(P2.GetData(), P2.Num()), false, Wire);
	UE::Grpc::EncodeFrame(MakeArrayView(P3.GetData(), P3.Num()), false, Wire);

	FGrpcFrameReader Reader;
	Reader.Append(MakeArrayView(Wire.GetData(), Wire.Num()));

	TArray<TArray<uint8>> Got;
	FGrpcFrame Frame;
	while (Reader.NextFrame(Frame))
	{
		Got.Add(Frame.Payload);
	}

	REQUIRE(Got.Num() == 3);
	CHECK(Got[0] == P1);
	CHECK(Got[1] == P2);
	CHECK(Got[2] == P3);
	CHECK(Reader.NumBufferedBytes() == 0);
	CHECK_FALSE(Reader.HasError());
}

TEST_CASE("GrpcCore::Framing::Reader reassembles a frame split across reads", "[GrpcCore][Framing][MustPass]")
{
	// A 200-byte payload, fed one byte at a time, so the 5-byte header itself is split.
	TArray<uint8> Payload;
	for (int32 i = 0; i < 200; ++i)
	{
		Payload.Add(static_cast<uint8>(i & 0xFF));
	}

	TArray<uint8> Wire;
	UE::Grpc::EncodeFrame(MakeArrayView(Payload.GetData(), Payload.Num()), false, Wire);

	FGrpcFrameReader Reader;
	FGrpcFrame Frame;

	// Append byte-by-byte: no whole frame appears until the very last byte arrives.
	for (int32 i = 0; i < Wire.Num(); ++i)
	{
		const bool bLast = (i == Wire.Num() - 1);
		Reader.Append(MakeArrayView(Wire.GetData() + i, 1));
		const bool bReady = Reader.NextFrame(Frame);
		if (!bLast)
		{
			CHECK_FALSE(bReady);
		}
		else
		{
			REQUIRE(bReady);
		}
		CHECK_FALSE(Reader.HasError());
	}

	CHECK(Frame.Payload == Payload);
}

TEST_CASE("GrpcCore::Framing::Reader handles a partial trailing frame", "[GrpcCore][Framing][MustPass]")
{
	// One whole frame followed by an incomplete second frame: the first decodes, the second
	// stays buffered (no error) until the rest arrives.
	const TArray<uint8> P1 = Bytes({ 0xAA, 0xBB });
	const TArray<uint8> P2 = Bytes({ 0xCC, 0xDD, 0xEE });

	TArray<uint8> Whole;
	UE::Grpc::EncodeFrame(MakeArrayView(P1.GetData(), P1.Num()), false, Whole);

	TArray<uint8> Second;
	UE::Grpc::EncodeFrame(MakeArrayView(P2.GetData(), P2.Num()), false, Second);

	FGrpcFrameReader Reader;
	// Feed the full first frame plus only the first 4 bytes of the second.
	Reader.Append(MakeArrayView(Whole.GetData(), Whole.Num()));
	Reader.Append(MakeArrayView(Second.GetData(), 4));

	FGrpcFrame Frame;
	REQUIRE(Reader.NextFrame(Frame));
	CHECK(Frame.Payload == P1);

	// Second frame not complete yet.
	CHECK_FALSE(Reader.NextFrame(Frame));
	CHECK_FALSE(Reader.HasError());
	CHECK(Reader.NumBufferedBytes() > 0);

	// Deliver the remainder; now the second frame completes.
	Reader.Append(MakeArrayView(Second.GetData() + 4, Second.Num() - 4));
	REQUIRE(Reader.NextFrame(Frame));
	CHECK(Frame.Payload == P2);
	CHECK(Reader.NumBufferedBytes() == 0);
}

TEST_CASE("GrpcCore::Framing::EmptyPayload frames and decodes", "[GrpcCore][Framing][MustPass]")
{
	TArray<uint8> Wire;
	UE::Grpc::EncodeFrame(MakeArrayView<const uint8>(nullptr, 0), false, Wire);
	REQUIRE(Wire.Num() == UE::Grpc::GrpcFrameHeaderSize);
	CHECK(Wire[0] == 0x00);
	CHECK(UE::Grpc::ReadBigEndianUint32(Wire.GetData() + 1) == 0u);

	FGrpcFrameReader Reader;
	Reader.Append(MakeArrayView(Wire.GetData(), Wire.Num()));

	FGrpcFrame Frame;
	REQUIRE(Reader.NextFrame(Frame));
	CHECK(Frame.Payload.Num() == 0);
	CHECK_FALSE(Frame.bCompressed);
}

TEST_CASE("GrpcCore::Framing::CompressedFlag round-trips", "[GrpcCore][Framing][MustPass]")
{
	const TArray<uint8> Payload = Bytes({ 0x01, 0x02, 0x03 });

	TArray<uint8> Wire;
	UE::Grpc::EncodeFrame(MakeArrayView(Payload.GetData(), Payload.Num()), /*bCompressed*/ true, Wire);
	CHECK(Wire[0] == 0x01); // compressed flag set

	FGrpcFrameReader Reader;
	Reader.Append(MakeArrayView(Wire.GetData(), Wire.Num()));

	FGrpcFrame Frame;
	REQUIRE(Reader.NextFrame(Frame));
	CHECK(Frame.bCompressed);
	CHECK(Frame.Payload == Payload);
}

TEST_CASE("GrpcCore::Framing::Reader survives odd chunk boundaries across many frames", "[GrpcCore][Framing][MustPass]")
{
	// Build 5 frames of varying sizes, then replay through chunk sizes that never align to a
	// frame boundary, asserting the same decoded sequence each time.
	TArray<TArray<uint8>> Payloads;
	for (int32 n = 0; n < 5; ++n)
	{
		TArray<uint8> P;
		for (int32 i = 0; i < (n * 7 + 1); ++i)
		{
			P.Add(static_cast<uint8>((n * 31 + i) & 0xFF));
		}
		Payloads.Add(MoveTemp(P));
	}

	TArray<uint8> Wire;
	for (const TArray<uint8>& P : Payloads)
	{
		UE::Grpc::EncodeFrame(MakeArrayView(P.GetData(), P.Num()), false, Wire);
	}

	for (int32 ChunkSize : { 1, 2, 3, 5, 7, 13 })
	{
		FGrpcFrameReader Reader;
		AppendChunked(Reader, Wire, ChunkSize);

		TArray<TArray<uint8>> Got;
		FGrpcFrame Frame;
		while (Reader.NextFrame(Frame))
		{
			Got.Add(Frame.Payload);
		}

		REQUIRE(Got.Num() == Payloads.Num());
		for (int32 i = 0; i < Payloads.Num(); ++i)
		{
			CHECK(Got[i] == Payloads[i]);
		}
		CHECK_FALSE(Reader.HasError());
		CHECK(Reader.NumBufferedBytes() == 0);
	}
}

TEST_CASE("GrpcCore::Framing::Reader rejects an oversized length and stops buffering", "[GrpcCore][Framing][MustPass]")
{
	FGrpcFrameReader Reader(/*InMaxReceiveMessageSize*/ 16);
	// Header announcing 17 bytes (one over the cap) plus a few payload bytes.
	Reader.Append(MakeArrayView(Bytes({ 0, 0, 0, 0, 17, 1, 2, 3 })));
	FGrpcFrame Frame;
	CHECK_FALSE(Reader.NextFrame(Frame));
	CHECK(Reader.HasError());
	CHECK(Reader.GetError() == EGrpcFrameReaderError::MessageTooLarge);
	CHECK(Reader.NumBufferedBytes() == 0); // released at the error

	// Later DATA is not buffered (a peer streaming toward the rejected length cannot grow memory).
	TArray<uint8> More;
	More.SetNumZeroed(4096);
	for (int32 Index = 0; Index < 64; ++Index)
	{
		Reader.Append(MakeArrayView(More));
	}
	CHECK(Reader.NumBufferedBytes() == 0);
	CHECK_FALSE(Reader.NextFrame(Frame));
	CHECK(Reader.GetError() == EGrpcFrameReaderError::MessageTooLarge);

	Reader.Reset();
	CHECK_FALSE(Reader.HasError());
	CHECK(Reader.GetError() == EGrpcFrameReaderError::None);
}

TEST_CASE("GrpcCore::Framing::Reader reports an undefined compressed flag as malformed", "[GrpcCore][Framing][MustPass]")
{
	FGrpcFrameReader Reader;
	Reader.Append(MakeArrayView(Bytes({ 2, 0, 0, 0, 1, 7 })));
	FGrpcFrame Frame;
	CHECK_FALSE(Reader.NextFrame(Frame));
	CHECK(Reader.HasError());
	CHECK(Reader.GetError() == EGrpcFrameReaderError::Malformed);
	CHECK(Reader.NumBufferedBytes() == 0);
	Reader.Append(MakeArrayView(Bytes({ 0, 0, 0, 0, 0 })));
	CHECK(Reader.NumBufferedBytes() == 0);
}

TEST_CASE("GrpcCore::Framing::Reader treats a length past int32 as too large even without a cap", "[GrpcCore][Framing][MustPass]")
{
	FGrpcFrameReader Reader(/*InMaxReceiveMessageSize*/ 0);
	Reader.Append(MakeArrayView(Bytes({ 0, 0xFF, 0xFF, 0xFF, 0xFF })));
	FGrpcFrame Frame;
	CHECK_FALSE(Reader.NextFrame(Frame));
	CHECK(Reader.GetError() == EGrpcFrameReaderError::MessageTooLarge);
}
