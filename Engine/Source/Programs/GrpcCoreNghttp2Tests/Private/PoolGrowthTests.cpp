// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Subchannel pool growth at SETTINGS_MAX_CONCURRENT_STREAMS over the real nghttp2 backend (in-memory
// byte transport). The server advertises a max of 1 concurrent stream. Once the client learns that, a
// second CONCURRENT RPC finds the first connection at capacity and the transport grows the pool to a
// second connection (rather than head-of-line blocking on one connection or opening one per RPC).

#include "CoreMinimal.h"
#include "TestHarness.h"

#include "GrpcCore/GrpcChannel.h"
#include "GrpcCore/GrpcResult.h"
#include "GrpcCore/GrpcStatus.h"
#include "GrpcCore/IGrpcTransport.h"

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

	// Echo handler that prefixes the reply with Prefix, so a test can tell which server (connection) answered.
	FServerHandler MakeEchoHandler(const FString& Prefix)
	{
		return [Prefix](const FString& /*Path*/, const FGrpcMetadata& /*Headers*/,
			const TArray<TArray<uint8>>& RequestMessages, FServerResponder& Responder)
		{
			FEchoRequest Req;
			if (RequestMessages.Num() > 0) { Req.ParseFromArray(RequestMessages[0]); }
			FEchoResponse Resp;
			Resp.Message = Prefix + Req.Message;
			Responder.PushMessage(Frame(Resp));
			Responder.Finish((int32)EGrpcStatus::Ok);
		};
	}

	void RegisterEcho(FNghttp2Harness& Harness, const FString& Prefix = FString())
	{
		Harness.SetHandler(TEXT("/grpc.test.v1.EchoService/Echo"), MakeEchoHandler(Prefix));
	}
}

TEST_CASE("GrpcCoreNghttp2::Pool grows when a connection hits MAX_CONCURRENT_STREAMS", "[GrpcCoreNghttp2][Pool][MustPass]")
{
	FGrpcConnectionPolicy Policy;
	Policy.KeepAliveIntervalSeconds = 0.0;
	Policy.IdleTimeoutSeconds = 0.0;
	Policy.MaxConnections = 4;

	FNghttp2Harness Harness(Policy, /*ServerMaxConcurrentStreams*/ 1);
	// Every server created for a new connection answers "new:<msg>"; the first connection's server "first:<msg>".
	RegisterEcho(Harness, TEXT("new:"));
	Harness.Server->SetHandler(TEXT("/grpc.test.v1.EchoService/Echo"), MakeEchoHandler(TEXT("first:")));

	// Warm up the first connection so the client receives the server SETTINGS (remote max = 1).
	{
		FEchoServiceStub WarmStub(Harness.GetChannel());
		FEchoRequest Req; Req.Message = TEXT("warmup");
		TFuture<FGrpcResult<FEchoResponse>> WarmFuture = WarmStub.Echo(Req);
		REQUIRE(PumpUntilReady(WarmFuture));
		REQUIRE(WarmFuture.Get().IsOk());
		CHECK(WarmFuture.Get().GetResponse().Message == TEXT("first:warmup"));
	}
	REQUIRE(Harness.GetConnectionsCreated() == 1);

	// Two CONCURRENT RPCs, issued WITHOUT pumping between them: the first reuses connection #1 (capacity
	// 1), the second finds it full and grows the pool to a second connection.
	FEchoServiceStub Stub(Harness.GetChannel());
	FEchoRequest A; A.Message = TEXT("a");
	FEchoRequest B; B.Message = TEXT("b");
	TFuture<FGrpcResult<FEchoResponse>> FA;
	TFuture<FGrpcResult<FEchoResponse>> FB;
	{
		// TransportThread mode: hold the transport thread so both starts run back to back before any pump,
		// as they do in GameThread mode (otherwise A could finish and free its slot before B is admitted).
		FTransportThreadHold Hold;
		FA = Stub.Echo(A);
		FB = Stub.Echo(B);
	}
	FlushTransportThread(); // TransportThread mode: the starts run on that thread

	// The pool grew immediately on the second concurrent stream (one connection per RPC is NOT what
	// happens — the first was reused; only the over-capacity second one created a new connection).
	CHECK(Harness.GetConnectionsCreated() == 2);

	REQUIRE(PumpUntilReady(FA));
	REQUIRE(PumpUntilReady(FB));
	REQUIRE(FA.Get().IsOk());
	REQUIRE(FB.Get().IsOk());
	// Placement: A reused the first connection, B went to the new one (each server tags its replies).
	CHECK(FA.Get().GetResponse().Message == TEXT("first:a"));
	CHECK(FB.Get().GetResponse().Message == TEXT("new:b"));

	// Two subchannels exist; the first connection carried the warmup and A (two streams), the second only B.
	REQUIRE(Harness.GetServerCount() == 2);
	CHECK(Harness.GetServer(0)->GetSeenStreamIds().Num() == 2);
	CHECK(Harness.GetServer(1)->GetSeenStreamIds().Num() == 1);
}

TEST_CASE("GrpcCoreNghttp2::Full pool queues one stream and rejects excess without creating connections", "[GrpcCoreNghttp2][Pool][MustPass]")
{
	FGrpcConnectionPolicy Policy;
	Policy.MaxConnections = 1;
	Policy.MaxPendingStreamsPerConnection = 1;
	Policy.KeepAliveIntervalSeconds = 0.0;
	FNghttp2Harness Harness(Policy, /*ServerMaxConcurrentStreams*/ 1);
	Harness.SetHandler(TEXT("/grpc.test.v1.EchoService/Pipe"),
		[](const FString&, const FGrpcMetadata&, const TArray<TArray<uint8>>&, FServerResponder& Responder)
		{
			Responder.Finish((int32)EGrpcStatus::Ok);
		});
	FEchoServiceStub Stub(Harness.GetChannel());

	// A completed warmup ensures the peer's SETTINGS_MAX_CONCURRENT_STREAMS is known.
	TSharedPtr<FGrpcBidiStreamCall<FEchoRequest, FEchoResponse>> Warm = Stub.Pipe();
	Warm->WritesDone();
	TFuture<FGrpcError> WarmDone = Warm->OnComplete();
	REQUIRE(PumpUntilReady(WarmDone));
	REQUIRE(WarmDone.Get().Status == EGrpcStatus::Ok);

	TSharedPtr<FGrpcBidiStreamCall<FEchoRequest, FEchoResponse>> First = Stub.Pipe();
	REQUIRE(PumpUntil([&Harness]() { return Harness.Server->GetSeenStreamIds().Num() >= 2; }));
	TSharedPtr<FGrpcBidiStreamCall<FEchoRequest, FEchoResponse>> Queued = Stub.Pipe();
	TSharedPtr<FGrpcBidiStreamCall<FEchoRequest, FEchoResponse>> Overflow = Stub.Pipe();
	TFuture<FGrpcError> OverflowDone = Overflow->OnComplete();
	REQUIRE(PumpUntilReady(OverflowDone));
	CHECK(OverflowDone.Get().Status == EGrpcStatus::Unavailable);
	CHECK(Harness.GetConnectionsCreated() == 1);
	CHECK(Harness.Server->GetSeenStreamIds().Num() == 2);

	First->Cancel();
	TFuture<FGrpcError> FirstDone = First->OnComplete();
	REQUIRE(PumpUntilReady(FirstDone));
	FEchoRequest Request;
	CHECK(Queued->Write(Request));
	Queued->WritesDone();
	TFuture<FGrpcError> QueuedDone = Queued->OnComplete();
	REQUIRE(PumpUntilReady(QueuedDone));
	CHECK(QueuedDone.Get().Status == EGrpcStatus::Ok);
	CHECK(Harness.Server->GetSeenStreamIds().Num() == 3);
	CHECK(Harness.GetConnectionsCreated() == 1);
}
