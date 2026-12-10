// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Non-OK gRPC status path over the real nghttp2 backend. The server sends initial response HEADERS then
// trailers carrying grpc-status=7 (PERMISSION_DENIED) + a percent-encoded grpc-message, with no body.
// This validates FNghttp2Stream::OnStreamClosed deriving the status from the grpc-status trailer (not the
// HTTP/2 error code) and the call layer surfacing it as an FGrpcError. Pumped via the FTSTicker.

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

TEST_CASE("GrpcCoreNghttp2::Unary surfaces a non-OK grpc-status trailer as an FGrpcError", "[GrpcCoreNghttp2][Error][MustPass]")
{
	FNghttp2Harness Harness;

	// Reject with PERMISSION_DENIED + a message, no response body.
	Harness.Server->SetHandler(TEXT("/grpc.test.v1.EchoService/Echo"),
		[](const FString& /*Path*/, const FGrpcMetadata& /*Headers*/,
			const TArray<TArray<uint8>>& /*RequestMessages*/, FServerResponder& Responder)
		{
			Responder.Finish((int32)EGrpcStatus::PermissionDenied, TEXT("nope, denied"));
		});

	FEchoServiceStub Stub(Harness.GetChannel());

	FEchoRequest Request;
	Request.Message = TEXT("please");

	TFuture<FGrpcResult<FEchoResponse>> Future = Stub.Echo(Request);
	REQUIRE(PumpUntilReady(Future));

	const FGrpcResult<FEchoResponse>& Result = Future.Get();
	REQUIRE(Result.IsError());
	CHECK(Result.GetError().Status == EGrpcStatus::PermissionDenied);
	CHECK(Result.GetError().Message == TEXT("nope, denied"));
	CHECK(Result.GetStatus() == EGrpcStatus::PermissionDenied);
}

TEST_CASE("GrpcCoreNghttp2::Unary surfaces a Trailers-Only grpc-status as an FGrpcError", "[GrpcCoreNghttp2][Error][TrailersOnly][MustPass]")
{
	FNghttp2Harness Harness;

	// "Trailers-Only" fast error: a SINGLE HEADERS block carrying :status + grpc-status with END_STREAM,
	// no DATA and no separate trailer block. The status must still be derived correctly (this is the
	// regression guard for the Trailers-Only fix — previously it was lost and surfaced as Unknown).
	Harness.Server->SetHandler(TEXT("/grpc.test.v1.EchoService/Echo"),
		[](const FString& /*Path*/, const FGrpcMetadata& /*Headers*/,
			const TArray<TArray<uint8>>& /*RequestMessages*/, FServerResponder& Responder)
		{
			Responder.FinishTrailersOnly((int32)EGrpcStatus::Unauthenticated, TEXT("missing token"));
		});

	FEchoServiceStub Stub(Harness.GetChannel());

	FEchoRequest Request;
	Request.Message = TEXT("hi");

	TFuture<FGrpcResult<FEchoResponse>> Future = Stub.Echo(Request);
	REQUIRE(PumpUntilReady(Future));

	const FGrpcResult<FEchoResponse>& Result = Future.Get();
	REQUIRE(Result.IsError());
	CHECK(Result.GetError().Status == EGrpcStatus::Unauthenticated);
	CHECK(Result.GetError().Message == TEXT("missing token"));
}

TEST_CASE("GrpcCoreNghttp2::grpc-message with a percent sign and non-ASCII text round-trips in trailers and Trailers-Only", "[GrpcCoreNghttp2][Error][MustPass]")
{
	// "%41" must come back as the three characters "%41": a server that did not percent-encode would send it raw and
	// the client's decoder would turn it into "A". The non-ASCII characters (e-acute, two CJK ideographs) go out as
	// UTF-8 percent escapes (gRPC spec: grpc-message is percent-encoded UTF-8).
	const FString Message = TEXT("100%41 sure: caf\u00E9 \u4E16\u754C");
	for (const bool bTrailersOnly : { false, true })
	{
		INFO("Trailers-Only: " << bTrailersOnly);
		FNghttp2Harness Harness;
		Harness.Server->SetHandler(TEXT("/grpc.test.v1.EchoService/Echo"),
			[Message, bTrailersOnly](const FString& /*Path*/, const FGrpcMetadata& /*Headers*/,
				const TArray<TArray<uint8>>& /*RequestMessages*/, FServerResponder& Responder)
			{
				if (bTrailersOnly)
				{
					Responder.FinishTrailersOnly((int32)EGrpcStatus::FailedPrecondition, Message);
				}
				else
				{
					Responder.Finish((int32)EGrpcStatus::FailedPrecondition, Message);
				}
			});

		FEchoServiceStub Stub(Harness.GetChannel());
		TFuture<FGrpcResult<FEchoResponse>> Future = Stub.Echo(FEchoRequest());
		REQUIRE(PumpUntilReady(Future));
		const FGrpcResult<FEchoResponse>& Result = Future.Get();
		REQUIRE(Result.IsError());
		CHECK(Result.GetError().Status == EGrpcStatus::FailedPrecondition);
		CHECK(Result.GetError().Message == Message);
	}
}

namespace
{
	// A hand-built RST_STREAM frame (RFC 9113 section 6.4) the test server writes verbatim.
	TArray<uint8> RstStreamFrame(int32 StreamId, uint32 ErrorCode)
	{
		return TArray<uint8>({ 0x00, 0x00, 0x04, 0x03, 0x00,
			(uint8)((StreamId >> 24) & 0x7F), (uint8)(StreamId >> 16), (uint8)(StreamId >> 8), (uint8)StreamId,
			(uint8)(ErrorCode >> 24), (uint8)(ErrorCode >> 16), (uint8)(ErrorCode >> 8), (uint8)ErrorCode });
	}
}

TEST_CASE("GrpcCoreNghttp2::A server RST_STREAM without grpc-status maps its HTTP/2 error code per the gRPC spec", "[GrpcCoreNghttp2][Error][MustPass]")
{
	// gRPC PROTOCOL-HTTP2.md "Errors" (grpc-core status_conversion): REFUSED_STREAM -> Unavailable, CANCEL -> Cancelled,
	// ENHANCE_YOUR_CALM -> ResourceExhausted, INADEQUATE_SECURITY -> PermissionDenied, every other code -> Internal.
	struct FCase
	{
		uint32 ErrorCode;
		EGrpcStatus Expected;
	};
	const FCase Cases[] =
	{
		{ NGHTTP2_NO_ERROR,            EGrpcStatus::Internal },
		{ NGHTTP2_PROTOCOL_ERROR,      EGrpcStatus::Internal },
		{ NGHTTP2_INTERNAL_ERROR,      EGrpcStatus::Internal },
		{ NGHTTP2_FLOW_CONTROL_ERROR,  EGrpcStatus::Internal },
		{ NGHTTP2_SETTINGS_TIMEOUT,    EGrpcStatus::Internal },
		{ NGHTTP2_STREAM_CLOSED,       EGrpcStatus::Internal },
		{ NGHTTP2_FRAME_SIZE_ERROR,    EGrpcStatus::Internal },
		{ NGHTTP2_REFUSED_STREAM,      EGrpcStatus::Unavailable },
		{ NGHTTP2_CANCEL,              EGrpcStatus::Cancelled },
		{ NGHTTP2_COMPRESSION_ERROR,   EGrpcStatus::Internal },
		{ NGHTTP2_CONNECT_ERROR,       EGrpcStatus::Internal },
		{ NGHTTP2_ENHANCE_YOUR_CALM,   EGrpcStatus::ResourceExhausted },
		{ NGHTTP2_INADEQUATE_SECURITY, EGrpcStatus::PermissionDenied },
		{ NGHTTP2_HTTP_1_1_REQUIRED,   EGrpcStatus::Internal },
	};

	FNghttp2Harness Harness;
	// The handler never answers: only the hand-built RST_STREAM ends each stream.
	Harness.Server->SetHandler(TEXT("/grpc.test.v1.EchoService/Echo"),
		[](const FString&, const FGrpcMetadata&, const TArray<TArray<uint8>>&, FServerResponder&) {});
	FEchoServiceStub Stub(Harness.GetChannel());

	int32 Started = 0;
	for (const FCase& Case : Cases)
	{
		INFO("HTTP/2 error code " << Case.ErrorCode);
		TFuture<FGrpcResult<FEchoResponse>> Future = Stub.Echo(FEchoRequest());
		++Started;
		REQUIRE(PumpUntil([&Harness, Started]() { return Harness.Server->GetSeenStreamIds().Num() == Started; }));
		const int32 StreamId = Harness.Server->GetSeenStreamIds().Last();
		Harness.Server->SendRawBytes(RstStreamFrame(StreamId, Case.ErrorCode));
		REQUIRE(PumpUntilReady(Future));
		REQUIRE(Future.Get().IsError());
		CHECK(Future.Get().GetError().Status == Case.Expected);
	}
}
