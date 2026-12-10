// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Compiling this file is most of the test: wrapper.proto (package epicgames.grpctest.v1) references
// grpctest.v1 types, so the generated code only compiles if those references are globally qualified.

#include "epicgames/grpctest/v1/wrapper.grpc.pb.h"
#include "epicgames/grpctest/v1/wrapper.pb.h"
#include "grpctest/v1/types.pb.h"

#include <catch2/catch_test_macros.hpp>
#include <type_traits>

TEST_CASE("ProtoCodegen::CrossPackageReferencesRoundTrip", "[ProtoCodegen][MustPass]")
{
	using epicgames::grpctest::v1::FWrapper;
	using ::grpctest::v1::EColor;
	using ::grpctest::v1::FPing;

	FWrapper Wrapper;
	CHECK(Wrapper.Color == EColor::ColorUnspecified);
	Wrapper.Ping.Emplace().Text = TEXT("single");
	Wrapper.Ping.GetValue().Color = EColor::ColorRed;
	Wrapper.Pings.Emplace_GetRef().Emplace().Text = TEXT("first");
	Wrapper.PingsByName.Add(TEXT("key")).Emplace().Text = TEXT("mapped");
	Wrapper.Color = EColor::ColorBlue;
	Wrapper.Colors.Add(EColor::ColorRed);
	Wrapper.Colors.Add(EColor::ColorBlue);
	Wrapper.Choice.Emplace<FPing>();
	Wrapper.Choice.Get<FPing>().Text = TEXT("alt");

	TArray<uint8> Bytes;
	REQUIRE(Wrapper.SerializeToArray(Bytes));
	FWrapper Decoded;
	REQUIRE(Decoded.ParseFromArray(Bytes));

	REQUIRE(Decoded.Ping.IsSet());
	CHECK(Decoded.Ping.GetValue().Text == TEXT("single"));
	CHECK(Decoded.Ping.GetValue().Color == EColor::ColorRed);
	REQUIRE(Decoded.Pings.Num() == 1);
	CHECK(Decoded.Pings[0].GetValue().Text == TEXT("first"));
	REQUIRE(Decoded.PingsByName.Contains(TEXT("key")));
	CHECK(Decoded.PingsByName[TEXT("key")].GetValue().Text == TEXT("mapped"));
	CHECK(Decoded.Color == EColor::ColorBlue);
	REQUIRE(Decoded.Colors.Num() == 2);
	CHECK(Decoded.Colors[1] == EColor::ColorBlue);
	REQUIRE(Decoded.Choice.IsType<FPing>());
	CHECK(Decoded.Choice.Get<FPing>().Text == TEXT("alt"));
}

TEST_CASE("ProtoCodegen::CrossPackageRpcRequestType", "[ProtoCodegen][MustPass]")
{
	// The stub's request type is the other package's message.
	using FStub = epicgames::grpctest::v1::FWrapperServiceStub;
	using FResult = decltype(std::declval<FStub&>().Wrap(std::declval<const ::grpctest::v1::FPing&>()));
	static_assert(std::is_same_v<FResult, TFuture<UE::Grpc::FGrpcResult<epicgames::grpctest::v1::FWrapper>>>);
	CHECK(FStub::ServiceName == FString(TEXT("epicgames.grpctest.v1.WrapperService")));
}
