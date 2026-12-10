// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// GOAWAY drain + reconnect over the real nghttp2 backend (in-memory byte transport). After the server
// sends GOAWAY, the client stops routing NEW streams to that (draining) connection; once it drains it
// closes, and the next RPC transparently reconnects on a FRESH connection.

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

	void RegisterEcho(FNghttp2Harness& Harness)
	{
		Harness.SetHandler(TEXT("/grpc.test.v1.EchoService/Echo"),
			[](const FString& /*Path*/, const FGrpcMetadata& /*Headers*/,
				const TArray<TArray<uint8>>& RequestMessages, FServerResponder& Responder)
			{
				FEchoRequest Req;
				if (RequestMessages.Num() > 0) { Req.ParseFromArray(RequestMessages[0]); }
				FEchoResponse Resp;
				Resp.Message = Req.Message;
				Responder.PushMessage(Frame(Resp));
				Responder.Finish((int32)EGrpcStatus::Ok);
			});
	}

	FGrpcResult<FEchoResponse> DoEcho(FNghttp2Harness& Harness, const FString& Msg)
	{
		FEchoServiceStub Stub(Harness.GetChannel());
		FEchoRequest Request;
		Request.Message = Msg;
		TFuture<FGrpcResult<FEchoResponse>> Future = Stub.Echo(Request);
		REQUIRE(PumpUntilReady(Future));
		return Future.Get();
	}
}

TEST_CASE("GrpcCoreNghttp2::GOAWAY drains the connection and the next RPC reconnects", "[GrpcCoreNghttp2][Goaway][MustPass]")
{
	FGrpcConnectionPolicy Policy;
	Policy.KeepAliveIntervalSeconds = 0.0; // isolate GOAWAY behaviour
	Policy.IdleTimeoutSeconds = 0.0;

	FNghttp2Harness Harness(Policy);
	RegisterEcho(Harness);

	// RPC #1 on the first connection.
	{
		const FGrpcResult<FEchoResponse> Result = DoEcho(Harness, TEXT("one"));
		REQUIRE(Result.IsOk());
		CHECK(Result.GetResponse().Message == TEXT("one"));
	}
	REQUIRE(Harness.GetConnectionsCreated() == 1);

	// Server goes away: it sends GOAWAY. With no in-flight streams the connection drains and closes.
	Harness.GetServer(0)->SendGoaway();
	REQUIRE(PumpUntil([&Harness]() { return Harness.GetChannel()->GetConnectivityState() == EGrpcConnectivityState::Idle; }));

	// RPC #2 transparently reconnects on a fresh connection.
	{
		const FGrpcResult<FEchoResponse> Result = DoEcho(Harness, TEXT("two"));
		REQUIRE(Result.IsOk());
		CHECK(Result.GetResponse().Message == TEXT("two"));
	}
	CHECK(Harness.GetConnectionsCreated() == 2);
	CHECK(Harness.GetChannel()->GetConnectivityState() == EGrpcConnectivityState::Ready);
}

TEST_CASE("GrpcCoreNghttp2::GOAWAY preserves accepted streams and refuses later stream ids", "[GrpcCoreNghttp2][Goaway][MustPass]")
{
	FGrpcConnectionPolicy Policy;
	Policy.IdleTimeoutSeconds = 0.0;
	Policy.KeepAliveIntervalSeconds = 0.0;
	Policy.MaxConnections = 1; // draining connection must not consume the replacement's slot
	FNghttp2Harness Harness(Policy);
	RegisterEcho(Harness);
	Harness.SetHandler(TEXT("/grpc.test.v1.EchoService/Pipe"),
		[](const FString&, const FGrpcMetadata&, const TArray<TArray<uint8>>&, FServerResponder& Responder)
		{
			Responder.Finish((int32)EGrpcStatus::Ok);
		});
	FEchoServiceStub Stub(Harness.GetChannel());
	TSharedPtr<FGrpcBidiStreamCall<FEchoRequest, FEchoResponse>> Accepted = Stub.Pipe();
	REQUIRE(PumpUntil([&Harness]() { return Harness.Server->GetSeenStreamIds().Num() == 1; }));
	const int32 LastAcceptedId = Harness.Server->GetSeenStreamIds()[0];
	TSharedPtr<FGrpcBidiStreamCall<FEchoRequest, FEchoResponse>> Refused = Stub.Pipe();
	REQUIRE(PumpUntil([&Harness]() { return Harness.Server->GetSeenStreamIds().Num() == 2; }));
	TFuture<FGrpcError> RefusedDone = Refused->OnComplete();

	Harness.Server->SendGoaway(LastAcceptedId);
	REQUIRE(PumpUntilReady(RefusedDone));
	CHECK(RefusedDone.Get().Status == EGrpcStatus::Unavailable);
	CHECK(Accepted->IsActive());

	// Route a new call to the replacement while the accepted stream remains in flight.
	CHECK(DoEcho(Harness, TEXT("replacement")).IsOk());
	CHECK(Harness.GetConnectionsCreated() == 2);
	Accepted->WritesDone();
	TFuture<FGrpcError> AcceptedDone = Accepted->OnComplete();
	REQUIRE(PumpUntilReady(AcceptedDone));
	CHECK(AcceptedDone.Get().Status == EGrpcStatus::Ok);
}

TEST_CASE("GrpcCoreNghttp2::GOAWAY with an error code is recorded by the test server and the next RPC reconnects", "[GrpcCoreNghttp2][Goaway][MustPass]")
{
	FGrpcConnectionPolicy Policy;
	Policy.KeepAliveIntervalSeconds = 0.0;
	Policy.IdleTimeoutSeconds = 0.0;
	FNghttp2Harness Harness(Policy);
	RegisterEcho(Harness);
	// This test sends an error GOAWAY on purpose: the harness teardown must not report it.
	Harness.ExpectServerProtocolErrors();

	REQUIRE(DoEcho(Harness, TEXT("one")).IsOk());
	CHECK_FALSE(Harness.GetServer(0)->HasProtocolErrors());

	Harness.GetServer(0)->SendGoaway(-1, NGHTTP2_ENHANCE_YOUR_CALM);
	REQUIRE(PumpUntil([&Harness]() { return Harness.GetChannel()->GetConnectivityState() != EGrpcConnectivityState::Ready; }));
	const TArray<uint32> SentCodes = Harness.GetServer(0)->GetSentErrorCodes();
	REQUIRE(SentCodes.Num() == 1);
	CHECK(SentCodes[0] == (uint32)NGHTTP2_ENHANCE_YOUR_CALM);
	CHECK(Harness.GetServer(0)->GetRecvErrors().Num() == 0);

	const FGrpcResult<FEchoResponse> Result = DoEcho(Harness, TEXT("two"));
	REQUIRE(Result.IsOk());
	CHECK(Result.GetResponse().Message == TEXT("two"));
	CHECK(Harness.GetConnectionsCreated() == 2);
	CHECK_FALSE(Harness.GetServer(1)->HasProtocolErrors());
}

// ---------------------------------------------------------------------------------------------------
// Connection loss on an established connection (review #6, #15). A connection error ends the nghttp2 session
// without a negative mem_recv2 result, and a peer close after Ready is not a failed connect: both must end the
// connection at once (in-flight calls complete) and the next call must connect again with no reconnect backoff.
// Each new call below is pumped for at most 30 ticks (0.3 s of virtual time), well under the 1 s backoff.
// ---------------------------------------------------------------------------------------------------

namespace
{
	constexpr int32 NoBackoffTicks = 30;

	// Records the transport's connectivity broadcasts (game thread in both modes).
	struct FStateRecorder
	{
		explicit FStateRecorder(FNghttp2Harness& InHarness) : Harness(InHarness)
		{
			Handle = Harness.GetTransport()->OnConnectivityStateChanged().AddLambda(
				[this](EGrpcConnectivityState State) { Observed.Add(State); });
		}
		~FStateRecorder() { Harness.GetTransport()->OnConnectivityStateChanged().Remove(Handle); }
		FNghttp2Harness& Harness;
		FDelegateHandle Handle;
		TArray<EGrpcConnectivityState> Observed;
	};

	FGrpcConnectionPolicy MakeConnectionLossPolicy()
	{
		FGrpcConnectionPolicy Policy;
		Policy.KeepAliveIntervalSeconds = 0.0;
		Policy.IdleTimeoutSeconds = 0.0;
		Policy.InitialReconnectBackoffSeconds = 1.0;
		Policy.ReconnectBackoffJitter = 0.0;
		return Policy;
	}

	// A call started right after the connection was lost succeeds on a new connection without waiting for backoff.
	void RequireImmediateReconnect(FNghttp2Harness& Harness, const FString& Msg)
	{
		FEchoServiceStub Stub(Harness.GetChannel());
		FEchoRequest Request;
		Request.Message = Msg;
		TFuture<FGrpcResult<FEchoResponse>> Future = Stub.Echo(Request);
		REQUIRE(PumpUntilReady(Future, NoBackoffTicks));
		const FGrpcResult<FEchoResponse> Result = Future.Get();
		INFO("status " << (int32)Result.GetStatus());
		REQUIRE(Result.IsOk());
		CHECK(Result.GetResponse().Message == Msg);
		CHECK(Harness.GetConnectionsCreated() == 2);
		CHECK(Harness.GetChannel()->GetConnectivityState() == EGrpcConnectivityState::Ready);
	}
}

TEST_CASE("GrpcCoreNghttp2::A connection-level protocol error fails the in-flight call at once and the next call reconnects", "[GrpcCoreNghttp2][Goaway][ConnectionLoss][MustPass]")
{
	FNghttp2Harness Harness(MakeConnectionLossPolicy());
	RegisterEcho(Harness); // every server, including the replacement
	// The first server never answers, so the call is still in flight when the violation arrives.
	Harness.Server->SetHandler(TEXT("/grpc.test.v1.EchoService/Echo"),
		[](const FString&, const FGrpcMetadata&, const TArray<TArray<uint8>>&, FServerResponder&) {});
	Harness.ExpectServerProtocolErrors(); // the client answers the violation with GOAWAY(PROTOCOL_ERROR)
	FStateRecorder States(Harness);

	FEchoServiceStub Stub(Harness.GetChannel());
	FEchoRequest Request;
	Request.Message = TEXT("stuck");
	FGrpcCallOptions Options;
	Options.Deadline = FTimespan::FromSeconds(30);
	TFuture<FGrpcResult<FEchoResponse>> Stuck = Stub.Echo(Request, Options);
	REQUIRE(PumpUntil([&Harness]() { return Harness.Server->GetSeenStreamIds().Num() == 1; }));
	REQUIRE(Harness.GetChannel()->GetConnectivityState() == EGrpcConnectivityState::Ready);

	// WINDOW_UPDATE on stream 0 with a zero increment: a connection error (RFC 9113 section 6.9). nghttp2 queues
	// GOAWAY(PROTOCOL_ERROR) and stops processing, but nghttp2_session_mem_recv2 still returns >= 0.
	const uint8 ZeroWindowUpdate[] = { 0x00, 0x00, 0x04, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 };
	Harness.Server->SendRawBytes(MakeArrayView(ZeroWindowUpdate, UE_ARRAY_COUNT(ZeroWindowUpdate)));

	// The call completes non-OK well before its 30 s deadline. A peer protocol violation ends in-flight streams with
	// PROTOCOL_ERROR, which maps to Internal (gRPC PROTOCOL-HTTP2.md), not Unavailable.
	REQUIRE(PumpUntilReady(Stuck, NoBackoffTicks));
	CHECK(Stuck.Get().GetStatus() == EGrpcStatus::Internal);
	CHECK(Harness.GetChannel()->GetConnectivityState() == EGrpcConnectivityState::Idle);

	RequireImmediateReconnect(Harness, TEXT("after protocol error"));
	CHECK_FALSE(States.Observed.Contains(EGrpcConnectivityState::TransientFailure));
}

TEST_CASE("GrpcCoreNghttp2::A server GOAWAY followed by a clean close goes Idle and the next call reconnects at once", "[GrpcCoreNghttp2][Goaway][ConnectionLoss][MustPass]")
{
	FNghttp2Harness Harness(MakeConnectionLossPolicy());
	RegisterEcho(Harness);
	REQUIRE(DoEcho(Harness, TEXT("one")).IsOk());
	REQUIRE(Harness.GetChannel()->GetConnectivityState() == EGrpcConnectivityState::Ready);
	FStateRecorder States(Harness);

	// Rolling deploy / MAX_CONNECTION_AGE: GOAWAY, then the server closes the socket. Both reach the client in the
	// same read pass.
	Harness.Server->SendGoaway();
	Harness.Server->CloseConnection();
	REQUIRE(PumpUntil([&Harness]() { return Harness.GetChannel()->GetConnectivityState() != EGrpcConnectivityState::Ready; }));
	CHECK(Harness.GetChannel()->GetConnectivityState() == EGrpcConnectivityState::Idle);

	RequireImmediateReconnect(Harness, TEXT("after goaway close"));
	CHECK_FALSE(States.Observed.Contains(EGrpcConnectivityState::TransientFailure));
}

TEST_CASE("GrpcCoreNghttp2::An abrupt server close of an idle Ready connection goes Idle and the next call reconnects at once", "[GrpcCoreNghttp2][Goaway][ConnectionLoss][MustPass]")
{
	FNghttp2Harness Harness(MakeConnectionLossPolicy());
	RegisterEcho(Harness);
	REQUIRE(DoEcho(Harness, TEXT("one")).IsOk());
	REQUIRE(Harness.GetChannel()->GetConnectivityState() == EGrpcConnectivityState::Ready);
	FStateRecorder States(Harness);

	// Load balancer idle close: no GOAWAY, the socket just ends.
	Harness.Server->CloseConnection();
	REQUIRE(PumpUntil([&Harness]() { return Harness.GetChannel()->GetConnectivityState() != EGrpcConnectivityState::Ready; }));
	CHECK(Harness.GetChannel()->GetConnectivityState() == EGrpcConnectivityState::Idle);

	RequireImmediateReconnect(Harness, TEXT("after abrupt close"));
	CHECK_FALSE(States.Observed.Contains(EGrpcConnectivityState::TransientFailure));
}

TEST_CASE("GrpcCoreNghttp2::An abrupt server close with a call in flight completes it Unavailable and the next call reconnects at once", "[GrpcCoreNghttp2][Goaway][ConnectionLoss][MustPass]")
{
	FNghttp2Harness Harness(MakeConnectionLossPolicy());
	RegisterEcho(Harness);
	Harness.Server->SetHandler(TEXT("/grpc.test.v1.EchoService/Echo"),
		[](const FString&, const FGrpcMetadata&, const TArray<TArray<uint8>>&, FServerResponder&) {});
	FStateRecorder States(Harness);

	FEchoServiceStub Stub(Harness.GetChannel());
	FEchoRequest Request;
	Request.Message = TEXT("in flight");
	TFuture<FGrpcResult<FEchoResponse>> InFlight = Stub.Echo(Request);
	REQUIRE(PumpUntil([&Harness]() { return Harness.Server->GetSeenStreamIds().Num() == 1; }));

	Harness.Server->CloseConnection();
	REQUIRE(PumpUntilReady(InFlight, NoBackoffTicks));
	CHECK(InFlight.Get().GetStatus() == EGrpcStatus::Unavailable);
	CHECK(Harness.GetChannel()->GetConnectivityState() == EGrpcConnectivityState::Idle);

	RequireImmediateReconnect(Harness, TEXT("after in-flight close"));
	CHECK_FALSE(States.Observed.Contains(EGrpcConnectivityState::TransientFailure));
}
