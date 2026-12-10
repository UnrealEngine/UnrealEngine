// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Off-game-thread first-load fallback: a TransportThread-policy transport created off the game thread before
// the Sockets/SSL modules are loaded must use GameThread mode (the transport thread cannot first-load them).
// The seam (SetTransportModuleLoadOverride) simulates "not loaded" without unloading real modules.

#include "CoreMinimal.h"
#include "TestHarness.h"

#include "Async/Async.h"
#include "Harness/TestWorkerThread.h"

#include "GrpcCore/GrpcCalls.h"
#include "GrpcCore/GrpcResult.h"
#include "GrpcCore/GrpcStatus.h"

#include "Harness/GrpcNghttp2TestUtils.h"
#include "Threading/GrpcTransportSettings.h"

#include "echo.pb.h"
#include "echo.grpc.pb.h"

#include <catch2/catch_test_macros.hpp>

using namespace UE::Grpc;

namespace
{
	using grpc::test::v1::FEchoRequest;
	using grpc::test::v1::FEchoResponse;
	using namespace UE::Grpc::Nghttp2;
	using namespace UE::Grpc::Nghttp2::Test;

	const TCHAR* const EchoPath = TEXT("/grpc.test.v1.EchoService/Echo");

	FGrpcConnectionPolicy MakePolicy()
	{
		FGrpcConnectionPolicy Policy;
		Policy.ThreadPolicy = EGrpcThreadPolicy::TransportThread;
		return Policy;
	}

	struct FScopedOverride
	{
		explicit FScopedOverride(const FTransportModuleLoadOverride& Override) { SetTransportModuleLoadOverride(Override); }
		~FScopedOverride() { ResetTransportModuleLoadOverride(); }
	};

	FTransportModuleLoadOverride MakeOverride(bool bOffGameThread, bool bSocketsLoaded, bool bSslLoaded)
	{
		FTransportModuleLoadOverride Override;
		Override.bOffGameThread = bOffGameThread;
		Override.bSocketsLoaded = bSocketsLoaded;
		Override.bSslLoaded = bSslLoaded;
		return Override;
	}

	FGrpcConnectionPolicy MakePlaintextPolicy()
	{
		FGrpcConnectionPolicy Policy = MakePolicy();
		Policy.bUsePlaintext = true;
		return Policy;
	}

	bool EchoOk(FNghttp2Harness& Harness)
	{
		Harness.Server->SetHandler(EchoPath,
			[](const FString&, const FGrpcMetadata&, const TArray<TArray<uint8>>& RequestMessages, FServerResponder& Responder)
			{
				FEchoResponse Resp;
				FEchoRequest Req;
				if (RequestMessages.Num() > 0 && Req.ParseFromArray(RequestMessages[0]))
				{
					Resp.Message = Req.Message;
				}
				Responder.PushMessage(Frame(Resp));
				Responder.Finish((int32)EGrpcStatus::Ok);
			});
		FEchoRequest Request;
		Request.Message = TEXT("fallback");
		TFuture<FString> Done = MakeUnaryCall<FEchoRequest, FEchoResponse>(Harness.GetChannel(), EchoPath, Request, FGrpcCallOptions())
			.Next([](FGrpcResult<FEchoResponse> Result)
			{
				return Result.IsOk() ? Result.GetResponse().Message : FString(TEXT("<error>"));
			});
		return PumpUntilWallClock([&Done]() { return Done.IsReady(); }) && Done.Get() == TEXT("fallback");
	}
}

TEST_CASE("GrpcCoreNghttp2::Off-game-thread create with unloaded modules falls back to GameThread mode",
	"[GrpcCoreNghttp2][TransportThreadFallback][MustPass]")
{
	if (!ShouldUseTransportThread(EGrpcThreadPolicy::TransportThread))
	{
		SKIP("TransportThread mode is disabled in this process");
	}
	FScopedOverride Scope(MakeOverride(true, false, true));
	FNghttp2Harness Harness(MakePolicy());
	CHECK(Harness.GetTransport()->GetThreadPolicy() == EGrpcThreadPolicy::GameThread);
	CHECK(EchoOk(Harness));
}

TEST_CASE("GrpcCoreNghttp2::Off-game-thread create with loaded modules keeps TransportThread mode",
	"[GrpcCoreNghttp2][TransportThreadFallback][MustPass]")
{
	if (!ShouldUseTransportThread(EGrpcThreadPolicy::TransportThread))
	{
		SKIP("TransportThread mode is disabled in this process");
	}
	FScopedOverride Scope(MakeOverride(true, true, true));
	FNghttp2Harness Harness(MakePolicy());
	CHECK(Harness.GetTransport()->GetThreadPolicy() == EGrpcThreadPolicy::TransportThread);
	CHECK(EchoOk(Harness));
}

TEST_CASE("GrpcCoreNghttp2::Create from a real worker thread with unloaded modules falls back to GameThread mode",
	"[GrpcCoreNghttp2][TransportThreadFallback][MustPass]")
{
	if (!ShouldUseTransportThread(EGrpcThreadPolicy::TransportThread))
	{
		SKIP("TransportThread mode is disabled in this process");
	}
	FTransportModuleLoadOverride Override;
	Override.bSocketsLoaded = false; // off-game-thread comes from the real worker thread
	FScopedOverride Scope(Override);
	TSharedPtr<FNghttp2Transport> Transport;
	TFuture<void> Worker;
	UE::Grpc::TestThreads::FJoinTestThreadsOnExit JoinWorker(Worker); // the worker writes Transport: join on a failed REQUIRE too
	Worker = UE::Grpc::TestThreads::RunOnTestThread([&Transport]()
	{
		Transport = FNghttp2Transport::Create(MakePolicy());
	});
	REQUIRE(PumpUntilWallClock([&Worker]() { return Worker.IsReady(); }));
	Worker.Wait();
	REQUIRE(Transport.IsValid());
	CHECK(Transport->GetThreadPolicy() == EGrpcThreadPolicy::GameThread);
	Transport.Reset();
}

TEST_CASE("GrpcCoreNghttp2::Seam off-game-thread decision",
	"[GrpcCoreNghttp2][TransportThreadFallback][MustPass]")
{
	{
		FScopedOverride Scope(MakeOverride(false, false, false));
		CHECK_FALSE(WouldFirstLoadTransportModulesOffGameThread(true));
	}
	{
		FScopedOverride Scope(MakeOverride(true, false, true));
		CHECK(WouldFirstLoadTransportModulesOffGameThread(true));
		CHECK(WouldFirstLoadTransportModulesOffGameThread(false));
	}
	{
		FScopedOverride Scope(MakeOverride(true, true, true));
		CHECK_FALSE(WouldFirstLoadTransportModulesOffGameThread(true));
	}
	{
		// SSL not loaded matters only for TLS.
		FScopedOverride Scope(MakeOverride(true, true, false));
		CHECK(WouldFirstLoadTransportModulesOffGameThread(true));
		CHECK_FALSE(WouldFirstLoadTransportModulesOffGameThread(false));
	}
}

TEST_CASE("GrpcCoreNghttp2::Off-game-thread plaintext create with SSL not loaded keeps TransportThread mode",
	"[GrpcCoreNghttp2][TransportThreadFallback][MustPass]")
{
	if (!ShouldUseTransportThread(EGrpcThreadPolicy::TransportThread))
	{
		SKIP("TransportThread mode is disabled in this process");
	}
	FScopedOverride Scope(MakeOverride(true, true, false));
	FNghttp2Harness Harness(MakePlaintextPolicy()); // mode check only: the harness channel speaks https
	CHECK(Harness.GetTransport()->GetThreadPolicy() == EGrpcThreadPolicy::TransportThread);
}

TEST_CASE("GrpcCoreNghttp2::Off-game-thread TLS create with SSL not loaded falls back to GameThread mode",
	"[GrpcCoreNghttp2][TransportThreadFallback][MustPass]")
{
	if (!ShouldUseTransportThread(EGrpcThreadPolicy::TransportThread))
	{
		SKIP("TransportThread mode is disabled in this process");
	}
	FScopedOverride Scope(MakeOverride(true, true, false));
	FGrpcConnectionPolicy Policy = MakePolicy();
	Policy.bUsePlaintext = false;
	FNghttp2Harness Harness(Policy);
	CHECK(Harness.GetTransport()->GetThreadPolicy() == EGrpcThreadPolicy::GameThread);
}
