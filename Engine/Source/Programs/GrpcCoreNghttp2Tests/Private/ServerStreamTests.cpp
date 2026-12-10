// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// End-to-end SERVER-STREAMING RPC over the real nghttp2 backend, driven through
// grpc.test.v1::FEchoServiceStub::Stream. The server handler pushes N framed FEchoResponse messages
// (as multiple HTTP/2 DATA frames on one stream) then a grpc-status trailer. FGrpcServerStreamCall
// delivers each via OnMessage() and resolves OnComplete() with the final FGrpcError. This proves the
// client de-frames multiple DATA frames correctly and surfaces completion. Pumped via the FTSTicker.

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

TEST_CASE("GrpcCoreNghttp2::ServerStream delivers N messages then an OK trailer", "[GrpcCoreNghttp2][Stream][MustPass]")
{
	FNghttp2Harness Harness;

	Harness.Server->SetHandler(TEXT("/grpc.test.v1.EchoService/Stream"),
		[](const FString& /*Path*/, const FGrpcMetadata& /*Headers*/,
			const TArray<TArray<uint8>>& RequestMessages, FServerResponder& Responder)
		{
			FEchoRequest Req;
			// No Catch2 assertion here: in TransportThread mode this runs on the transport thread. A bad request
			// fails the client's status check instead.
			if (RequestMessages.Num() != 1 || !Req.ParseFromArray(RequestMessages[0]))
			{
				Responder.Finish((int32)EGrpcStatus::InvalidArgument, TEXT("bad request"));
				return;
			}

			const int32 Count = Req.Repeat;
			for (int32 i = 0; i < Count; ++i)
			{
				FEchoResponse Resp;
				Resp.Message = FString::Printf(TEXT("%s-%d"), *Req.Message, i);
				Resp.Index = i;
				Responder.PushMessage(Frame(Resp));
			}
			Responder.Finish((int32)EGrpcStatus::Ok);
		});

	FEchoServiceStub Stub(Harness.GetChannel());

	FEchoRequest Request;
	Request.Message = TEXT("tick");
	Request.Repeat = 3;

	TSharedPtr<FGrpcServerStreamCall<FEchoRequest, FEchoResponse>> Call = Stub.Stream(Request);
	REQUIRE(Call.IsValid());

	TArray<FString> Received;
	Call->OnMessage().AddLambda([&Received](const FEchoResponse& Resp)
	{
		Received.Add(Resp.Message);
	});

	TFuture<FGrpcError> Complete = Call->OnComplete();
	REQUIRE(PumpUntilReady(Complete));

	const FGrpcError Final = Complete.Get();
	CHECK(Final.Status == EGrpcStatus::Ok);

	REQUIRE(Received.Num() == 3);
	CHECK(Received[0] == TEXT("tick-0"));
	CHECK(Received[1] == TEXT("tick-1"));
	CHECK(Received[2] == TEXT("tick-2"));
	CHECK_FALSE(Call->IsActive());
}

TEST_CASE("GrpcCoreNghttp2::ServerStream surfaces a non-OK completion after a partial stream", "[GrpcCoreNghttp2][Stream][MustPass]")
{
	FNghttp2Harness Harness;

	Harness.Server->SetHandler(TEXT("/grpc.test.v1.EchoService/Stream"),
		[](const FString& /*Path*/, const FGrpcMetadata& /*Headers*/,
			const TArray<TArray<uint8>>& /*RequestMessages*/, FServerResponder& Responder)
		{
			FEchoResponse Resp;
			Resp.Message = TEXT("partial");
			Resp.Index = 0;
			Responder.PushMessage(Frame(Resp));
			Responder.Finish((int32)EGrpcStatus::Unavailable, TEXT("backend gone"));
		});

	FEchoServiceStub Stub(Harness.GetChannel());

	FEchoRequest Request;
	Request.Message = TEXT("go");
	Request.Repeat = 1;

	TSharedPtr<FGrpcServerStreamCall<FEchoRequest, FEchoResponse>> Call = Stub.Stream(Request);
	REQUIRE(Call.IsValid());

	int32 MessageCount = 0;
	Call->OnMessage().AddLambda([&MessageCount](const FEchoResponse&) { ++MessageCount; });

	TFuture<FGrpcError> Complete = Call->OnComplete();
	REQUIRE(PumpUntilReady(Complete));

	const FGrpcError Final = Complete.Get();
	CHECK(MessageCount == 1); // the pre-failure message was delivered
	CHECK(Final.Status == EGrpcStatus::Unavailable);
	CHECK(Final.Message == TEXT("backend gone"));
}
