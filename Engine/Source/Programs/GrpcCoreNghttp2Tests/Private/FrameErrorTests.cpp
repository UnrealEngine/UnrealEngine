// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Inbound frame errors over the real nghttp2 backend (in-memory byte transport). A response DATA frame that
// announces a message over the receive cap (4 MiB) completes the call at once with RESOURCE_EXHAUSTED; an
// undefined compressed-flag byte completes it with INTERNAL. Either way the call resets its stream (the
// server observes RST_STREAM) without waiting for the server, and the close that follows does not complete
// the call again (a second promise fulfillment would assert). The server handlers never finish: only the
// client's reset can end these streams. Runs in the process's thread mode (default TransportThread; the
// GameThread run uses -GrpcTransportThread=0). The TransportThread-completion cases run the call's frame error
// handling (complete, then Cancel()) inline inside the data callback on the transport thread; in a GameThread
// process they fall back to game-thread completion.

#include "CoreMinimal.h"
#include "TestHarness.h"

#include "GrpcCore/GrpcCalls.h"
#include "GrpcCore/GrpcError.h"
#include "GrpcCore/GrpcResult.h"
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

	// A frame header announcing 4 MiB + 1 bytes (one over the default receive cap), plus a few payload bytes.
	TArray<uint8> OversizedFrameStart()
	{
		return TArray<uint8>({ 0, 0x00, 0x40, 0x00, 0x01, 1, 2, 3 });
	}

	// A frame whose compressed-flag byte is undefined (only 0 and 1 are valid).
	TArray<uint8> MalformedFrame()
	{
		return TArray<uint8>({ 2, 0, 0, 0, 1, 7 });
	}

	// After the call completed: let the reset reach the server and the transport's close reach the call.
	void PumpAfterCompletion(FNghttp2Harness& Harness)
	{
		CHECK(PumpUntil([&Harness]() { return Harness.Server->DidObserveRstStream(); }));
		for (int32 Tick = 0; Tick < 8; ++Tick)
		{
			TickOnce();
		}
	}
}

TEST_CASE("GrpcCoreNghttp2::Unary oversized response completes ResourceExhausted and resets the stream", "[GrpcCoreNghttp2][FrameErrors][MustPass]")
{
	FNghttp2Harness Harness;
	Harness.Server->SetHandler(TEXT("/grpc.test.v1.EchoService/Echo"),
		[](const FString& /*Path*/, const FGrpcMetadata& /*Headers*/,
			const TArray<TArray<uint8>>& /*RequestMessages*/, FServerResponder& Responder)
		{
			Responder.PushMessage(OversizedFrameStart()); // and never finish
		});

	FEchoServiceStub Stub(Harness.GetChannel());
	TFuture<FGrpcResult<FEchoResponse>> Future = Stub.Echo(FEchoRequest());
	REQUIRE(PumpUntilReady(Future));
	REQUIRE(Future.Get().IsError());
	CHECK(Future.Get().GetError().Status == EGrpcStatus::ResourceExhausted);
	PumpAfterCompletion(Harness);
	CHECK(Future.Get().GetError().Status == EGrpcStatus::ResourceExhausted);
}

TEST_CASE("GrpcCoreNghttp2::Unary malformed response frame completes Internal and resets the stream", "[GrpcCoreNghttp2][FrameErrors][MustPass]")
{
	FNghttp2Harness Harness;
	Harness.Server->SetHandler(TEXT("/grpc.test.v1.EchoService/Echo"),
		[](const FString& /*Path*/, const FGrpcMetadata& /*Headers*/,
			const TArray<TArray<uint8>>& /*RequestMessages*/, FServerResponder& Responder)
		{
			Responder.PushMessage(MalformedFrame());
		});

	FEchoServiceStub Stub(Harness.GetChannel());
	TFuture<FGrpcResult<FEchoResponse>> Future = Stub.Echo(FEchoRequest());
	REQUIRE(PumpUntilReady(Future));
	REQUIRE(Future.Get().IsError());
	CHECK(Future.Get().GetError().Status == EGrpcStatus::Internal);
	PumpAfterCompletion(Harness);
}

TEST_CASE("GrpcCoreNghttp2::ServerStream oversized message after a good one completes ResourceExhausted and resets", "[GrpcCoreNghttp2][FrameErrors][MustPass]")
{
	FNghttp2Harness Harness;
	Harness.Server->SetHandler(TEXT("/grpc.test.v1.EchoService/Stream"),
		[](const FString& /*Path*/, const FGrpcMetadata& /*Headers*/,
			const TArray<TArray<uint8>>& /*RequestMessages*/, FServerResponder& Responder)
		{
			FEchoResponse Resp;
			Resp.Message = TEXT("good");
			Responder.PushMessage(Frame(Resp));
			Responder.PushMessage(OversizedFrameStart());
		});

	FEchoServiceStub Stub(Harness.GetChannel());
	TSharedPtr<FGrpcServerStreamCall<FEchoRequest, FEchoResponse>> Call = Stub.Stream(FEchoRequest());
	REQUIRE(Call.IsValid());
	int32 Received = 0;
	Call->OnMessage().AddLambda([&Received](const FEchoResponse&) { ++Received; });
	TFuture<FGrpcError> Complete = Call->OnComplete();
	REQUIRE(PumpUntilReady(Complete));
	CHECK(Complete.Get().Status == EGrpcStatus::ResourceExhausted);
	CHECK(Received == 1);
	CHECK_FALSE(Call->IsActive());
	PumpAfterCompletion(Harness);
	CHECK(Received == 1);
}

TEST_CASE("GrpcCoreNghttp2::Bidi malformed response frame completes Internal and resets the stream", "[GrpcCoreNghttp2][FrameErrors][MustPass]")
{
	FNghttp2Harness Harness;
	Harness.Server->SetHandler(TEXT("/grpc.test.v1.EchoService/Pipe"),
		[](const FString& /*Path*/, const FGrpcMetadata& /*Headers*/,
			const TArray<TArray<uint8>>& /*RequestMessages*/, FServerResponder& Responder)
		{
			Responder.PushMessage(MalformedFrame());
		});

	FEchoServiceStub Stub(Harness.GetChannel());
	TSharedPtr<FGrpcBidiStreamCall<FEchoRequest, FEchoResponse>> Call = Stub.Pipe();
	REQUIRE(Call.IsValid());
	FEchoRequest Request;
	Request.Message = TEXT("x");
	CHECK(Call->Write(Request));
	Call->WritesDone();
	TFuture<FGrpcError> Complete = Call->OnComplete();
	REQUIRE(PumpUntilReady(Complete));
	CHECK(Complete.Get().Status == EGrpcStatus::Internal);
	CHECK_FALSE(Call->IsActive());
	PumpAfterCompletion(Harness);
}

TEST_CASE("GrpcCoreNghttp2::Unary oversized response with transport-thread completion cancels from the data callback", "[GrpcCoreNghttp2][FrameErrors][MustPass]")
{
	FNghttp2Harness Harness;
	Harness.Server->SetHandler(TEXT("/grpc.test.v1.EchoService/Echo"),
		[](const FString& /*Path*/, const FGrpcMetadata& /*Headers*/,
			const TArray<TArray<uint8>>& /*RequestMessages*/, FServerResponder& Responder)
		{
			Responder.PushMessage(OversizedFrameStart()); // and never finish
		});

	FGrpcCallOptions Options;
	Options.CompletionThread = EGrpcCompletionThread::TransportThread;
	TFuture<FGrpcResult<FEchoResponse>> Future = MakeUnaryCall<FEchoRequest, FEchoResponse>(
		Harness.GetChannel(), TEXT("/grpc.test.v1.EchoService/Echo"), FEchoRequest(), Options);
	REQUIRE(PumpUntilReady(Future));
	REQUIRE(Future.Get().IsError());
	CHECK(Future.Get().GetError().Status == EGrpcStatus::ResourceExhausted);
	PumpAfterCompletion(Harness);
	CHECK(Future.Get().GetError().Status == EGrpcStatus::ResourceExhausted);
}

TEST_CASE("GrpcCoreNghttp2::ServerStream malformed frame with transport-thread completion cancels from the data callback", "[GrpcCoreNghttp2][FrameErrors][MustPass]")
{
	FNghttp2Harness Harness;
	Harness.Server->SetHandler(TEXT("/grpc.test.v1.EchoService/Stream"),
		[](const FString& /*Path*/, const FGrpcMetadata& /*Headers*/,
			const TArray<TArray<uint8>>& /*RequestMessages*/, FServerResponder& Responder)
		{
			FEchoResponse Resp;
			Resp.Message = TEXT("good");
			Responder.PushMessage(Frame(Resp));
			Responder.PushMessage(MalformedFrame());
		});

	FGrpcCallOptions Options;
	Options.CompletionThread = EGrpcCompletionThread::TransportThread;
	TSharedPtr<FGrpcServerStreamCall<FEchoRequest, FEchoResponse>> Call = MakeServerStreamCall<FEchoRequest, FEchoResponse>(
		Harness.GetChannel(), TEXT("/grpc.test.v1.EchoService/Stream"), FEchoRequest(), Options);
	REQUIRE(Call.IsValid());
	TFuture<FGrpcError> Complete = Call->OnComplete();
	REQUIRE(PumpUntilReady(Complete));
	CHECK(Complete.Get().Status == EGrpcStatus::Internal);
	CHECK_FALSE(Call->IsActive());
	PumpAfterCompletion(Harness);
	CHECK(Complete.Get().Status == EGrpcStatus::Internal);
}
