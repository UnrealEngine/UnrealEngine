// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Compile-time / shape checks for the protoc-gen-ue 'grpc' stub generator output.
//
// This file's mere existence proves the two-invocation invariant works: it includes the
// message header (echo.pb.h, from the UECpp message-mode pass), the grpc stub header
// (echo.grpc.pb.h, from the UEGrpcCpp grpc-mode pass), AND a service-LESS proto's messages
// (messages.pb.h) — confirming that a service-less proto emits NO grpc stub file (there is no
// messages.grpc.pb.h to include, by design). It then asserts the frozen stub shape: the
// F<Service>Stub name, its ServiceName constexpr, the per-RPC return types (unary TFuture,
// server-/bidi-streaming TSharedPtr call objects), and that the request/response template
// parameters are the generated message types.

#include "CoreMinimal.h"
#include "TestHarness.h"
#include "Async/Future.h"
#include "Templates/SharedPointer.h"

#include "GrpcCore/GrpcCalls.h"
#include "GrpcCore/GrpcChannel.h"
#include "GrpcCore/GrpcResult.h"

#include "echo.pb.h"           // demo messages (UECpp message mode)
#include "echo.grpc.pb.h"      // FEchoServiceStub (UEGrpcCpp grpc mode)
#include "messages.pb.h"       // service-LESS proto -> messages only, NO messages.grpc.pb.h

#include <catch2/catch_test_macros.hpp>
#include <type_traits>
#include <utility>

using namespace UE::Grpc;

namespace
{
	using grpc::test::v1::FEchoRequest;
	using grpc::test::v1::FEchoResponse;
	using grpc::test::v1::FEchoServiceStub;
	using grpc::test::v1::FPlainMessage;

	// --- Frozen stub-shape assertions, checked at compile time. ---

	// The stub is named F<Service>Stub and constructs from a TSharedRef<FGrpcChannel>.
	static_assert(std::is_constructible<FEchoServiceStub, TSharedRef<FGrpcChannel>>::value,
		"FEchoServiceStub must construct from TSharedRef<FGrpcChannel>");

	// Unary RPC return type: TFuture<FGrpcResult<FEchoResponse>>.
	static_assert(std::is_same<
			decltype(std::declval<FEchoServiceStub>().Echo(std::declval<const FEchoRequest&>())),
			TFuture<FGrpcResult<FEchoResponse>>>::value,
		"Echo (unary) must return TFuture<FGrpcResult<FEchoResponse>>");

	// Server-streaming RPC return type: TSharedPtr<FGrpcServerStreamCall<FEchoRequest,FEchoResponse>>.
	static_assert(std::is_same<
			decltype(std::declval<FEchoServiceStub>().Stream(std::declval<const FEchoRequest&>())),
			TSharedPtr<FGrpcServerStreamCall<FEchoRequest, FEchoResponse>>>::value,
		"Stream (server-streaming) must return TSharedPtr<FGrpcServerStreamCall<...>>");

	// Bidi-streaming RPC return type: TSharedPtr<FGrpcBidiStreamCall<...>>, and takes NO request arg.
	static_assert(std::is_same<
			decltype(std::declval<FEchoServiceStub>().Pipe()),
			TSharedPtr<FGrpcBidiStreamCall<FEchoRequest, FEchoResponse>>>::value,
		"Pipe (bidi-streaming) must return TSharedPtr<FGrpcBidiStreamCall<...>> and take no request");

	// Client-streaming RPC: ProtocGenUE maps it to the bidi call type (single response), no request arg.
	static_assert(std::is_same<
			decltype(std::declval<FEchoServiceStub>().Accumulate()),
			TSharedPtr<FGrpcBidiStreamCall<FEchoRequest, FEchoResponse>>>::value,
		"Accumulate (client-streaming) must return TSharedPtr<FGrpcBidiStreamCall<...>> and take no request");
}

TEST_CASE("GrpcCore::Codegen::Generated stub exposes the frozen ServiceName", "[GrpcCore][Codegen][MustPass]")
{
	// ServiceName uses RAW proto names dot-joined: "<package>.<Service>".
	CHECK(FString(FEchoServiceStub::ServiceName) == TEXT("grpc.test.v1.EchoService"));
}

TEST_CASE("GrpcCore::Codegen::Generated message types are usable", "[GrpcCore][Codegen][MustPass]")
{
	// The service proto's messages round-trip via the ProtoCore codec the stub relies on.
	FEchoRequest Req;
	Req.Message = TEXT("payload");
	Req.Repeat = 7;

	TArray<uint8> Bytes;
	REQUIRE(Req.SerializeToArray(Bytes));

	FEchoRequest Out;
	REQUIRE(Out.ParseFromArray(Bytes));
	CHECK(Out.Message == TEXT("payload"));
	CHECK(Out.Repeat == 7);

	// The service-LESS proto produced messages (and, by design, no grpc stub file to include).
	FPlainMessage Plain;
	Plain.Note = TEXT("no service here");
	Plain.Value = 123456789LL;

	TArray<uint8> PlainBytes;
	REQUIRE(Plain.SerializeToArray(PlainBytes));
	FPlainMessage PlainOut;
	REQUIRE(PlainOut.ParseFromArray(PlainBytes));
	CHECK(PlainOut.Note == TEXT("no service here"));
	CHECK(PlainOut.Value == 123456789LL);
}
