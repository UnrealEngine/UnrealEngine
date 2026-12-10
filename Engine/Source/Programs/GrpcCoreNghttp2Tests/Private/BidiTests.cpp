// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// End-to-end BIDI RPC over the real nghttp2 backend, driven through grpc.test.v1::FEchoServiceStub::Pipe.
// The client writes M request frames then WritesDone (half-close via the data provider's EOF path); the
// server replies only after the half-close (it is NOT interleaved), echoing each request back as a response
// frame, then finishes OK. This validates queued request writes, the clean half-close
// (NGHTTP2_DATA_FLAG_EOF) and multi-frame response de-framing on the client. Interleaved bidi (each write
// after the previous reply, which drives the data provider's DEFERRED/resume path) and large messages under
// flow control are in FlowControlTests.cpp. Pumped via the FTSTicker.

#include "CoreMinimal.h"
#include "TestHarness.h"

#include "GrpcCore/GrpcError.h"
#include "GrpcCore/GrpcStatus.h"

#include "Harness/GrpcNghttp2TestUtils.h"

#include "echo.pb.h"
#include "echo.grpc.pb.h"

#include <catch2/catch_test_macros.hpp>

using namespace UE::Grpc;

namespace
{
	using grpc::test::v1::FEchoRequest;
	using grpc::test::v1::FEchoResponse;
	using grpc::test::v1::FEchoServiceStub;

	using namespace UE::Grpc::Nghttp2::Test;
}

TEST_CASE("GrpcCoreNghttp2::Bidi echoes each client write then finishes OK", "[GrpcCoreNghttp2][Bidi][MustPass]")
{
	FNghttp2Harness Harness;

	// The harness server dispatches once the client half-closes (END_STREAM), with every request frame
	// already de-framed. Echo each request payload straight back, in order, then finish OK.
	Harness.Server->SetHandler(TEXT("/grpc.test.v1.EchoService/Pipe"),
		[](const FString& /*Path*/, const FGrpcMetadata& /*Headers*/,
			const TArray<TArray<uint8>>& RequestMessages, FServerResponder& Responder)
		{
			for (int32 i = 0; i < RequestMessages.Num(); ++i)
			{
				FEchoRequest Req;
				FEchoResponse Resp;
				if (Req.ParseFromArray(RequestMessages[i]))
				{
					Resp.Message = Req.Message;
				}
				Resp.Index = i;
				Responder.PushMessage(Frame(Resp));
			}
			Responder.Finish((int32)EGrpcStatus::Ok);
		});

	FEchoServiceStub Stub(Harness.GetChannel());

	TSharedPtr<FGrpcBidiStreamCall<FEchoRequest, FEchoResponse>> Call = Stub.Pipe();
	REQUIRE(Call.IsValid());

	TArray<FString> Received;
	Call->OnMessage().AddLambda([&Received](const FEchoResponse& Resp)
	{
		Received.Add(Resp.Message);
	});

	// Write three requests, then half-close, all before the next pump: they normally go out in one flush, so this
	// does not reliably reach the data provider's DEFERRED/resume path (the ping-pong test in FlowControlTests.cpp
	// does).
	const TArray<FString> Outbound = { TEXT("a"), TEXT("b"), TEXT("c") };
	for (const FString& Msg : Outbound)
	{
		FEchoRequest Req;
		Req.Message = Msg;
		CHECK(Call->Write(Req));
	}
	Call->WritesDone();

	TFuture<FGrpcError> Complete = Call->OnComplete();
	REQUIRE(PumpUntilReady(Complete));

	const FGrpcError Final = Complete.Get();
	CHECK(Final.Status == EGrpcStatus::Ok);

	REQUIRE(Received.Num() == 3);
	CHECK(Received[0] == TEXT("a"));
	CHECK(Received[1] == TEXT("b"));
	CHECK(Received[2] == TEXT("c"));
}

// Client-streaming (Accumulate): the stub returns the bidi call type. The client writes N requests, half-closes,
// and the server replies with exactly ONE response (messages joined by ",", index = N) then finishes OK.
TEST_CASE("GrpcCoreNghttp2::Client-streaming delivers one response after the client half-closes", "[GrpcCoreNghttp2][Bidi][ClientStream][MustPass]")
{
	FNghttp2Harness Harness;

	Harness.Server->SetHandler(TEXT("/grpc.test.v1.EchoService/Accumulate"),
		[](const FString& /*Path*/, const FGrpcMetadata& /*Headers*/,
			const TArray<TArray<uint8>>& RequestMessages, FServerResponder& Responder)
		{
			FString Joined;
			for (int32 i = 0; i < RequestMessages.Num(); ++i)
			{
				FEchoRequest Req;
				if (Req.ParseFromArray(RequestMessages[i]))
				{
					Joined += (i > 0 ? TEXT(",") : TEXT("")) + Req.Message;
				}
			}
			FEchoResponse Resp;
			Resp.Message = Joined;
			Resp.Index = RequestMessages.Num();
			Responder.PushMessage(Frame(Resp));
			Responder.Finish((int32)EGrpcStatus::Ok);
		});

	FEchoServiceStub Stub(Harness.GetChannel());

	TSharedPtr<FGrpcBidiStreamCall<FEchoRequest, FEchoResponse>> Call = Stub.Accumulate();
	REQUIRE(Call.IsValid());

	TArray<FEchoResponse> Received;
	Call->OnMessage().AddLambda([&Received](const FEchoResponse& Resp)
	{
		Received.Add(Resp);
	});

	for (const TCHAR* Msg : { TEXT("x"), TEXT("y"), TEXT("z") })
	{
		FEchoRequest Req;
		Req.Message = Msg;
		CHECK(Call->Write(Req));
	}
	Call->WritesDone();

	TFuture<FGrpcError> Complete = Call->OnComplete();
	REQUIRE(PumpUntilReady(Complete));
	CHECK(Complete.Get().Status == EGrpcStatus::Ok);

	REQUIRE(Received.Num() == 1);
	CHECK(Received[0].Message == TEXT("x,y,z"));
	CHECK(Received[0].Index == 3);
}

TEST_CASE("GrpcCoreNghttp2::Client-streaming with zero writes still completes with a single response", "[GrpcCoreNghttp2][Bidi][ClientStream][MustPass]")
{
	FNghttp2Harness Harness;

	Harness.Server->SetHandler(TEXT("/grpc.test.v1.EchoService/Accumulate"),
		[](const FString& /*Path*/, const FGrpcMetadata& /*Headers*/,
			const TArray<TArray<uint8>>& RequestMessages, FServerResponder& Responder)
		{
			FEchoResponse Resp;
			Resp.Index = RequestMessages.Num();
			Responder.PushMessage(Frame(Resp));
			Responder.Finish((int32)EGrpcStatus::Ok);
		});

	FEchoServiceStub Stub(Harness.GetChannel());
	TSharedPtr<FGrpcBidiStreamCall<FEchoRequest, FEchoResponse>> Call = Stub.Accumulate();
	REQUIRE(Call.IsValid());

	int32 Count = 0;
	int32 LastIndex = -1;
	Call->OnMessage().AddLambda([&](const FEchoResponse& Resp) { ++Count; LastIndex = Resp.Index; });
	Call->WritesDone();

	TFuture<FGrpcError> Complete = Call->OnComplete();
	REQUIRE(PumpUntilReady(Complete));
	CHECK(Complete.Get().Status == EGrpcStatus::Ok);
	CHECK(Count == 1);
	CHECK(LastIndex == 0);
}

namespace
{
	// A hand-built HTTP/2 frame (RFC 9113 section 4.1) around Payload.
	TArray<uint8> Http2Frame(uint8 Type, uint8 Flags, int32 StreamId, const TArray<uint8>& Payload)
	{
		TArray<uint8> Out({ (uint8)(Payload.Num() >> 16), (uint8)(Payload.Num() >> 8), (uint8)Payload.Num(), Type, Flags,
			(uint8)((StreamId >> 24) & 0x7F), (uint8)(StreamId >> 16), (uint8)(StreamId >> 8), (uint8)StreamId });
		Out.Append(Payload);
		return Out;
	}

	// HPACK string literal (no Huffman), length under 127.
	void AppendHpackString(TArray<uint8>& Out, const ANSICHAR* Text)
	{
		const int32 Len = FCStringAnsi::Strlen(Text);
		Out.Add((uint8)Len);
		Out.Append((const uint8*)Text, Len);
	}

	// HPACK "literal header field without indexing, new name" (RFC 7541 section 6.2.2): leaves the dynamic tables alone,
	// so it does not disturb the test server's own HPACK encoder state.
	void AppendHpackLiteral(TArray<uint8>& Out, const ANSICHAR* Name, const ANSICHAR* Value)
	{
		Out.Add(0x00);
		AppendHpackString(Out, Name);
		AppendHpackString(Out, Value);
	}
}

// A server that ends a bidi call with trailers + END_STREAM while the client side is still open, and does NOT send
// RST_STREAM (nghttp2 servers do, grpc-core and other servers may not): the client must complete the call with the
// trailer status at once and reset its own side with RST_STREAM(NO_ERROR), not wait for WritesDone. The response is
// written as raw frames because the test server's nghttp2 session would add the RST_STREAM itself.
TEST_CASE("GrpcCoreNghttp2::Bidi completes on server trailers with END_STREAM while the client is still writing", "[GrpcCoreNghttp2][Bidi][MustPass]")
{
	FNghttp2Harness Harness;
	// Runs only on the client's half-close, which never happens here: the raw frames below are the whole response.
	Harness.Server->SetHandler(TEXT("/grpc.test.v1.EchoService/Pipe"),
		[](const FString&, const FGrpcMetadata&, const TArray<TArray<uint8>>&, FServerResponder&) {});

	FEchoServiceStub Stub(Harness.GetChannel());
	TSharedPtr<FGrpcBidiStreamCall<FEchoRequest, FEchoResponse>> Call = Stub.Pipe();
	REQUIRE(Call.IsValid());
	TArray<FString> Received;
	Call->OnMessage().AddLambda([&Received](const FEchoResponse& Resp) { Received.Add(Resp.Message); });
	FEchoRequest Request;
	Request.Message = TEXT("still writing");
	CHECK(Call->Write(Request)); // and no WritesDone
	TFuture<FGrpcError> Complete = Call->OnComplete();

	REQUIRE(PumpUntil([&Harness]() { return Harness.Server->GetSeenStreamIds().Num() == 1 && Harness.Server->GetOpenStreamCount() == 1; }));
	const int32 StreamId = Harness.Server->GetSeenStreamIds()[0];

	// Response HEADERS (:status 200 is static table index 8; content-type as a literal), one message, then trailers
	// with END_STREAM.
	TArray<uint8> Headers({ 0x88 });
	AppendHpackLiteral(Headers, "content-type", "application/grpc");
	FEchoResponse Response;
	Response.Message = TEXT("last word");
	TArray<uint8> Trailers;
	AppendHpackLiteral(Trailers, "grpc-status", "5");
	AppendHpackLiteral(Trailers, "grpc-message", "gone");
	TArray<uint8> Raw = Http2Frame(NGHTTP2_HEADERS, NGHTTP2_FLAG_END_HEADERS, StreamId, Headers);
	Raw.Append(Http2Frame(NGHTTP2_DATA, NGHTTP2_FLAG_NONE, StreamId, Frame(Response)));
	Raw.Append(Http2Frame(NGHTTP2_HEADERS, NGHTTP2_FLAG_END_HEADERS | NGHTTP2_FLAG_END_STREAM, StreamId, Trailers));
	Harness.Server->SendRawBytes(Raw);

	// Bounded: without the fix the call never completes (the stream stays half-closed (remote)).
	REQUIRE(PumpUntilReady(Complete, 64));
	CHECK(Complete.Get().Status == EGrpcStatus::NotFound);
	CHECK(Complete.Get().Message == TEXT("gone"));
	REQUIRE(Received.Num() == 1);
	CHECK(Received[0] == TEXT("last word"));
	CHECK_FALSE(Call->IsActive());
	// The client reset its still-open side: the server's stream closes (RST_STREAM NO_ERROR is not a protocol error).
	CHECK(PumpUntil([&Harness]() { return Harness.Server->GetOpenStreamCount() == 0; }));
}
