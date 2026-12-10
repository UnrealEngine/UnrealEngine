// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Idle-timeout over the real nghttp2 backend (in-memory byte transport). With a short IdleTimeout and
// keepalive disabled, a connection with no active streams self-closes once the idle window elapses; the
// transport then lazily creates a FRESH connection for the next RPC. Virtual time is advanced by pumping
// the FTSTicker with a large delta.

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
				FEchoResponse Resp;
				FEchoRequest Req;
				if (RequestMessages.Num() > 0) { Req.ParseFromArray(RequestMessages[0]); }
				Resp.Message = Req.Message; // echo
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

TEST_CASE("GrpcCoreNghttp2::Idle connection self-closes and the next RPC reconnects", "[GrpcCoreNghttp2][IdleTimeout][MustPass]")
{
	FGrpcConnectionPolicy Policy;
	Policy.IdleTimeoutSeconds = 1.0;        // close after 1s with no active streams
	Policy.KeepAliveIntervalSeconds = 0.0;  // keepalive off (would otherwise reset/PING during idle)

	FNghttp2Harness Harness(Policy);
	RegisterEcho(Harness);

	// RPC #1 establishes the first connection.
	{
		const FGrpcResult<FEchoResponse> Result = DoEcho(Harness, TEXT("one"));
		REQUIRE(Result.IsOk());
		CHECK(Result.GetResponse().Message == TEXT("one"));
	}
	REQUIRE(Harness.GetConnectionsCreated() == 1);
	REQUIRE(Harness.GetChannel()->GetConnectivityState() == EGrpcConnectivityState::Ready);

	// Fast-forward past the idle window: the now-idle connection closes itself.
	TickOnce(2.0f);
	CHECK(Harness.GetChannel()->GetConnectivityState() == EGrpcConnectivityState::Idle);

	// RPC #2 transparently spins up a fresh connection and succeeds.
	{
		const FGrpcResult<FEchoResponse> Result = DoEcho(Harness, TEXT("two"));
		REQUIRE(Result.IsOk());
		CHECK(Result.GetResponse().Message == TEXT("two"));
	}
	CHECK(Harness.GetConnectionsCreated() == 2); // a second connection was created
	CHECK(Harness.GetChannel()->GetConnectivityState() == EGrpcConnectivityState::Ready);
}

TEST_CASE("GrpcCoreNghttp2::Idle timer ignores active streams", "[GrpcCoreNghttp2][IdleTimeout][MustPass]")
{
	FGrpcConnectionPolicy Policy;
	Policy.IdleTimeoutSeconds = 1.0;
	Policy.KeepAliveIntervalSeconds = 0.0;
	FNghttp2Harness Harness(Policy);
	FEchoServiceStub Stub(Harness.GetChannel());
	TSharedPtr<FGrpcBidiStreamCall<FEchoRequest, FEchoResponse>> Call = Stub.Pipe();
	REQUIRE(PumpUntil([&Harness]() { return Harness.Server->GetSeenStreamIds().Num() == 1; }));

	TickOnce(2.0f);
	CHECK(Harness.GetChannel()->GetConnectivityState() == EGrpcConnectivityState::Ready);
	CHECK(Harness.GetConnectionsCreated() == 1);

	TFuture<FGrpcError> Complete = Call->OnComplete();
	Call->Cancel();
	REQUIRE(PumpUntilReady(Complete));
	TickOnce(2.0f);
	CHECK(Harness.GetChannel()->GetConnectivityState() == EGrpcConnectivityState::Idle);
}
