// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// EGrpcStatus <-> wire-code mapping and FGrpcError / FGrpcResult behaviour.
//
// The numeric values of EGrpcStatus are NORMATIVE: they equal the integer carried in the
// 'grpc-status' HTTP/2 trailer. These tests pin all 17 canonical codes to their wire values,
// validate the int-> status helpers (including out-of-range clamping), the LexToString
// spellings (which must mirror the legacy GrpcClient module), and the FGrpcError / FGrpcResult
// wrappers the call layer hands back to callers.

#include "CoreMinimal.h"
#include "TestHarness.h"

#include "GrpcCore/GrpcError.h"
#include "GrpcCore/GrpcResult.h"
#include "GrpcCore/GrpcStatus.h"
#include "GrpcCore/IGrpcTransport.h"

#include <catch2/catch_test_macros.hpp>

using namespace UE::Grpc;

TEST_CASE("GrpcCore::Status::Enum values equal the gRPC wire codes 0..16", "[GrpcCore][Status][MustPass]")
{
	CHECK(static_cast<int32>(EGrpcStatus::Ok)                 == 0);
	CHECK(static_cast<int32>(EGrpcStatus::Cancelled)          == 1);
	CHECK(static_cast<int32>(EGrpcStatus::Unknown)            == 2);
	CHECK(static_cast<int32>(EGrpcStatus::InvalidArgument)    == 3);
	CHECK(static_cast<int32>(EGrpcStatus::DeadlineExceeded)   == 4);
	CHECK(static_cast<int32>(EGrpcStatus::NotFound)           == 5);
	CHECK(static_cast<int32>(EGrpcStatus::AlreadyExists)      == 6);
	CHECK(static_cast<int32>(EGrpcStatus::PermissionDenied)   == 7);
	CHECK(static_cast<int32>(EGrpcStatus::ResourceExhausted)  == 8);
	CHECK(static_cast<int32>(EGrpcStatus::FailedPrecondition) == 9);
	CHECK(static_cast<int32>(EGrpcStatus::Aborted)            == 10);
	CHECK(static_cast<int32>(EGrpcStatus::OutOfRange)         == 11);
	CHECK(static_cast<int32>(EGrpcStatus::Unimplemented)      == 12);
	CHECK(static_cast<int32>(EGrpcStatus::Internal)           == 13);
	CHECK(static_cast<int32>(EGrpcStatus::Unavailable)        == 14);
	CHECK(static_cast<int32>(EGrpcStatus::DataLoss)           == 15);
	CHECK(static_cast<int32>(EGrpcStatus::Unauthenticated)    == 16);
}

TEST_CASE("GrpcCore::Status::LexFromGrpcStatusInt accepts 0..16 and rejects others", "[GrpcCore][Status][MustPass]")
{
	for (int32 Wire = 0; Wire <= 16; ++Wire)
	{
		EGrpcStatus Out = EGrpcStatus::Ok;
		REQUIRE(LexFromGrpcStatusInt(Wire, Out));
		CHECK(static_cast<int32>(Out) == Wire);
	}

	// Out-of-range values are rejected and leave OutStatus untouched.
	EGrpcStatus Sentinel = EGrpcStatus::DataLoss;
	CHECK_FALSE(LexFromGrpcStatusInt(-1, Sentinel));
	CHECK(Sentinel == EGrpcStatus::DataLoss);
	CHECK_FALSE(LexFromGrpcStatusInt(17, Sentinel));
	CHECK(Sentinel == EGrpcStatus::DataLoss);
	CHECK_FALSE(LexFromGrpcStatusInt(9999, Sentinel));
	CHECK(Sentinel == EGrpcStatus::DataLoss);
}

TEST_CASE("GrpcCore::Status::GrpcStatusFromInt clamps unknown to Unknown", "[GrpcCore][Status][MustPass]")
{
	CHECK(GrpcStatusFromInt(0)  == EGrpcStatus::Ok);
	CHECK(GrpcStatusFromInt(14) == EGrpcStatus::Unavailable);
	CHECK(GrpcStatusFromInt(16) == EGrpcStatus::Unauthenticated);
	CHECK(GrpcStatusFromInt(-5) == EGrpcStatus::Unknown);
	CHECK(GrpcStatusFromInt(17) == EGrpcStatus::Unknown);
}

TEST_CASE("GrpcCore::Status::LexToString spellings mirror legacy GrpcClient", "[GrpcCore][Status][MustPass]")
{
	CHECK(FString(LexToString(EGrpcStatus::Ok))                 == TEXT("OK"));
	CHECK(FString(LexToString(EGrpcStatus::Cancelled))          == TEXT("CANCELLED"));
	CHECK(FString(LexToString(EGrpcStatus::Unknown))            == TEXT("UNKNOWN"));
	CHECK(FString(LexToString(EGrpcStatus::InvalidArgument))    == TEXT("INVALID_ARGUMENT"));
	CHECK(FString(LexToString(EGrpcStatus::DeadlineExceeded))   == TEXT("DEADLINE_EXCEEDED"));
	CHECK(FString(LexToString(EGrpcStatus::NotFound))           == TEXT("NOT_FOUND"));
	CHECK(FString(LexToString(EGrpcStatus::AlreadyExists))      == TEXT("ALREADY_EXISTS"));
	CHECK(FString(LexToString(EGrpcStatus::PermissionDenied))   == TEXT("PERMISSION_DENIED"));
	CHECK(FString(LexToString(EGrpcStatus::ResourceExhausted))  == TEXT("RESOURCE_EXHAUSTED"));
	CHECK(FString(LexToString(EGrpcStatus::FailedPrecondition)) == TEXT("FAILED_PRECONDITION"));
	CHECK(FString(LexToString(EGrpcStatus::Aborted))            == TEXT("ABORTED"));
	CHECK(FString(LexToString(EGrpcStatus::OutOfRange))         == TEXT("OUT_OF_RANGE"));
	CHECK(FString(LexToString(EGrpcStatus::Unimplemented))      == TEXT("UNIMPLEMENTED"));
	CHECK(FString(LexToString(EGrpcStatus::Internal))           == TEXT("INTERNAL"));
	CHECK(FString(LexToString(EGrpcStatus::Unavailable))        == TEXT("UNAVAILABLE"));
	CHECK(FString(LexToString(EGrpcStatus::DataLoss))           == TEXT("DATA_LOSS"));
	CHECK(FString(LexToString(EGrpcStatus::Unauthenticated))    == TEXT("UNAUTHENTICATED"));
}

TEST_CASE("GrpcCore::Status::LexToString names every connectivity state", "[GrpcCore][Status][MustPass]")
{
	CHECK(FString(LexToString(EGrpcConnectivityState::Idle))             == TEXT("Idle"));
	CHECK(FString(LexToString(EGrpcConnectivityState::Connecting))       == TEXT("Connecting"));
	CHECK(FString(LexToString(EGrpcConnectivityState::Ready))            == TEXT("Ready"));
	CHECK(FString(LexToString(EGrpcConnectivityState::TransientFailure)) == TEXT("TransientFailure"));
	CHECK(FString(LexToString(EGrpcConnectivityState::Shutdown))         == TEXT("Shutdown"));
}

TEST_CASE("GrpcCore::Status::FGrpcError ToString and IsOk", "[GrpcCore][Status][MustPass]")
{
	const FGrpcError Ok(EGrpcStatus::Ok);
	CHECK(Ok.IsOk());
	CHECK(Ok.Message.IsEmpty());
	CHECK(Ok.ToString() == TEXT("OK"));

	const FGrpcError Err(EGrpcStatus::Unavailable, TEXT("connection reset"));
	CHECK_FALSE(Err.IsOk());
	CHECK(Err.Status == EGrpcStatus::Unavailable);
	CHECK(Err.ToString() == TEXT("UNAVAILABLE: connection reset"));

	// Default-constructed error is Unknown (never silently "OK").
	const FGrpcError Def;
	CHECK(Def.Status == EGrpcStatus::Unknown);
	CHECK_FALSE(Def.IsOk());
}

TEST_CASE("GrpcCore::Status::FGrpcResult ok and error branches", "[GrpcCore][Status][MustPass]")
{
	// Default-constructed result holds an Unknown error, not a response.
	FGrpcResult<int32> Default;
	CHECK_FALSE(Default.IsOk());
	CHECK(Default.IsError());
	CHECK(Default.GetStatus() == EGrpcStatus::Unknown);

	FGrpcResult<int32> Ok = FGrpcResult<int32>::MakeOk(42);
	REQUIRE(Ok.IsOk());
	CHECK_FALSE(Ok.IsError());
	CHECK(Ok.GetResponse() == 42);
	CHECK(Ok.GetStatus() == EGrpcStatus::Ok);

	FGrpcResult<int32> Err = FGrpcResult<int32>::MakeError(FGrpcError(EGrpcStatus::NotFound, TEXT("missing")));
	REQUIRE(Err.IsError());
	CHECK_FALSE(Err.IsOk());
	CHECK(Err.GetError().Status == EGrpcStatus::NotFound);
	CHECK(Err.GetError().Message == TEXT("missing"));
	CHECK(Err.GetStatus() == EGrpcStatus::NotFound);
}
