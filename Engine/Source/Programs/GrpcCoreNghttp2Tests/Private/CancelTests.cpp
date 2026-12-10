// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// CANCEL over the real nghttp2 backend: the client opens a server-stream whose handler never finishes,
// then calls Cancel(). FNghttp2Stream::Cancel issues an RST_STREAM(CANCEL); the server-side session
// observes the reset, and the client's OnClosed fires exactly once with EGrpcStatus::Cancelled (mapped
// from NGHTTP2_CANCEL through on_stream_close). Pumped via the FTSTicker.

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

TEST_CASE("GrpcCoreNghttp2::Cancel issues RST_STREAM and completes once as Cancelled", "[GrpcCoreNghttp2][Cancel][MustPass]")
{
	FNghttp2Harness Harness;

	// Handler never produces a response — the stream stays open until the client cancels.
	Harness.Server->SetHandler(TEXT("/grpc.test.v1.EchoService/Stream"),
		[](const FString& /*Path*/, const FGrpcMetadata& /*Headers*/,
			const TArray<TArray<uint8>>& /*RequestMessages*/, FServerResponder& /*Responder*/)
		{
			// Intentionally do nothing: leave the RPC hanging.
		});

	FEchoServiceStub Stub(Harness.GetChannel());

	FEchoRequest Request;
	Request.Message = TEXT("forever");
	Request.Repeat = 0;

	TSharedPtr<FGrpcServerStreamCall<FEchoRequest, FEchoResponse>> Call = Stub.Stream(Request);
	REQUIRE(Call.IsValid());

	TFuture<FGrpcError> Complete = Call->OnComplete();

	// Let the request flush to the server (connect + submit + dispatch the no-op handler), then cancel.
	REQUIRE(PumpUntil([&]() { return Harness.Server->GetSeenStreamIds().Num() >= 1; }));
	Call->Cancel();

	REQUIRE(PumpUntilReady(Complete));
	CHECK(Complete.Get().Status == EGrpcStatus::Cancelled);

	// The server-side session must see the RST_STREAM(CANCEL) (TransportThread mode: it is sent on the transport
	// thread, possibly after the local completion).
	CHECK(PumpUntil([&Harness]() { return Harness.Server->DidObserveRstStream(); }));
}

TEST_CASE("GrpcCoreNghttp2::Cancel on a started stream fires OnClosed exactly once with Cancelled", "[GrpcCoreNghttp2][Cancel][MustPass]")
{
	FNghttp2Harness Harness;
	Harness.Server->SetHandler(TEXT("/grpc.test.v1.EchoService/Stream"),
		[](const FString& /*Path*/, const FGrpcMetadata& /*Headers*/,
			const TArray<TArray<uint8>>& /*RequestMessages*/, FServerResponder& /*Responder*/)
		{
			// Intentionally do nothing: leave the RPC hanging.
		});

	// The raw stream, so OnClosed itself is counted (a future can only resolve once). Game-thread completion: binding
	// right after StartCall is safe, nothing is delivered before the next tick.
	TSharedRef<IGrpcClientStream> Stream = Harness.GetChannel()->StartCall(TEXT("/grpc.test.v1.EchoService/Stream"), FGrpcCallOptions());
	int32 Closes = 0; // game thread only
	EGrpcStatus ClosedStatus = EGrpcStatus::Unknown;
	Stream->OnClosed().BindLambda([&Closes, &ClosedStatus](EGrpcStatus Status, const FGrpcMetadata& /*Trailers*/)
	{
		++Closes;
		ClosedStatus = Status;
	});
	FEchoRequest Request;
	Request.Message = TEXT("forever");
	Stream->SendMessage(Frame(Request));
	Stream->SendWritesDone();

	REQUIRE(PumpUntil([&Harness]() { return Harness.Server->GetSeenStreamIds().Num() >= 1; }));
	CHECK(Closes == 0);
	Stream->Cancel();
	REQUIRE(PumpUntil([&Closes]() { return Closes >= 1; }));
	CHECK(PumpUntil([&Harness]() { return Harness.Server->DidObserveRstStream(); }));

	// Give a wrong second close every chance to arrive (a late server-side close, the RST echo), and a second Cancel.
	Stream->Cancel();
	for (int32 Tick = 0; Tick < 20; ++Tick)
	{
		TickOnce();
	}
	CHECK(Closes == 1);
	CHECK(ClosedStatus == EGrpcStatus::Cancelled);
	Stream->OnClosed().Unbind();
}
