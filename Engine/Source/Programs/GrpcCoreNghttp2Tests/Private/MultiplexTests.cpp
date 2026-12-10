// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// MULTIPLEXING: open 3+ concurrent RPCs (a mix of unary + server-stream) on the SAME FNghttp2Transport
// / single FNghttp2Connection, interleave their server responses, and assert all complete with correct,
// non-cross-contaminated payloads over DISTINCT HTTP/2 stream ids. This proves the CONTRACT: one reused
// connection, full stream multiplexing, never connection-per-RPC. Pumped via the FTSTicker.

#include "CoreMinimal.h"
#include "TestHarness.h"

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
}

TEST_CASE("GrpcCoreNghttp2::Multiplex runs concurrent unary + server-stream RPCs on one connection", "[GrpcCoreNghttp2][Multiplex][MustPass]")
{
	FNghttp2Harness Harness;

	// Unary echo handler.
	Harness.Server->SetHandler(TEXT("/grpc.test.v1.EchoService/Echo"),
		[](const FString& /*Path*/, const FGrpcMetadata& /*Headers*/,
			const TArray<TArray<uint8>>& RequestMessages, FServerResponder& Responder)
		{
			FEchoResponse Resp;
			if (RequestMessages.Num() > 0)
			{
				FEchoRequest Req;
				if (Req.ParseFromArray(RequestMessages[0])) { Resp.Message = Req.Message; }
			}
			Responder.PushMessage(Frame(Resp));
			Responder.Finish((int32)EGrpcStatus::Ok);
		});

	// Server-stream handler emits `repeat` messages prefixed with the request message.
	Harness.Server->SetHandler(TEXT("/grpc.test.v1.EchoService/Stream"),
		[](const FString& /*Path*/, const FGrpcMetadata& /*Headers*/,
			const TArray<TArray<uint8>>& RequestMessages, FServerResponder& Responder)
		{
			FEchoRequest Req;
			if (RequestMessages.Num() > 0) { Req.ParseFromArray(RequestMessages[0]); }
			for (int32 i = 0; i < Req.Repeat; ++i)
			{
				FEchoResponse Resp;
				Resp.Message = FString::Printf(TEXT("%s-%d"), *Req.Message, i);
				Resp.Index = i;
				Responder.PushMessage(Frame(Resp));
			}
			Responder.Finish((int32)EGrpcStatus::Ok);
		});

	FEchoServiceStub Stub(Harness.GetChannel());

	// Open two unary calls + one server-stream concurrently (before pumping), so they are all in flight
	// on the one connection at once.
	FEchoRequest UReq1; UReq1.Message = TEXT("uno");
	FEchoRequest UReq2; UReq2.Message = TEXT("dos");
	TFuture<FGrpcResult<FEchoResponse>> U1 = Stub.Echo(UReq1);
	TFuture<FGrpcResult<FEchoResponse>> U2 = Stub.Echo(UReq2);

	FEchoRequest SReq; SReq.Message = TEXT("s"); SReq.Repeat = 2;
	TSharedPtr<FGrpcServerStreamCall<FEchoRequest, FEchoResponse>> SCall = Stub.Stream(SReq);
	REQUIRE(SCall.IsValid());

	TArray<FString> StreamReceived;
	SCall->OnMessage().AddLambda([&StreamReceived](const FEchoResponse& Resp) { StreamReceived.Add(Resp.Message); });
	TFuture<FGrpcError> SComplete = SCall->OnComplete();

	// Pump until all three complete.
	REQUIRE(PumpUntil([&]() { return U1.IsReady() && U2.IsReady() && SComplete.IsReady(); }));

	// Each unary call got its OWN echoed payload — no cross-contamination across streams.
	REQUIRE(U1.Get().IsOk());
	REQUIRE(U2.Get().IsOk());
	CHECK(U1.Get().GetResponse().Message == TEXT("uno"));
	CHECK(U2.Get().GetResponse().Message == TEXT("dos"));

	CHECK(SComplete.Get().Status == EGrpcStatus::Ok);
	REQUIRE(StreamReceived.Num() == 2);
	CHECK(StreamReceived[0] == TEXT("s-0"));
	CHECK(StreamReceived[1] == TEXT("s-1"));

	// CONTRACT: a single connection multiplexed all three RPCs over DISTINCT, odd (client-initiated)
	// HTTP/2 stream ids.
	const TArray<int32>& StreamIds = Harness.Server->GetSeenStreamIds();
	CHECK(StreamIds.Num() == 3);
	TSet<int32> Distinct(StreamIds);
	CHECK(Distinct.Num() == 3);
	for (int32 Id : StreamIds)
	{
		CHECK((Id % 2) == 1); // client-initiated stream ids are odd
	}
}
