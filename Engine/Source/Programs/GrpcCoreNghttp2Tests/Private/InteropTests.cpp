// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// OPT-IN interop tests: the real FNghttp2Transport + real FSocketByteTransport (BSD sockets / SChannel-free
// engine SSL) against a REFERENCE gRPC implementation (Python grpcio). Hidden from normal runs ([.] tag)
// and additionally gated on environment variables, so a default run never touches the network.
//
// ---------------------------------------------------------------------------------------------------
// HOW TO RUN (nothing below is checked into the depot; it all lives in a throwaway directory)
//
//   1) Reference server (any scratch dir, e.g. /tmp/grpcref):
//        python3 -m venv venv && ./venv/bin/pip install grpcio grpcio-tools
//        cp <depot>/Engine/Source/Programs/GrpcCoreNghttp2Tests/Proto/echo.proto .
//        ./venv/bin/python -m grpc_tools.protoc -I. --python_out=. --grpc_python_out=. echo.proto
//      Write server.py implementing grpc.test.v1.EchoService with this contract (message = request.message):
//        Echo:   "sleep:<ms>"        sleep then echo
//                "error:<code>:<txt>" abort with that numeric gRPC status and details <txt>
//                "md:<key>"          reply with the value of request metadata <key>
//                "reset-peers"       clear the set of distinct client peers seen
//                "peers"             reply with the number of distinct client peers (TCP connections) seen
//                "cancelled-count"   reply with how many "slow" streams the server saw cancelled
//                anything else       echo the message
//        Stream: emits `repeat` responses {message, index=i}; when message == "slow" sleeps 100ms between
//                messages and counts a cancelled RPC (ctx.is_active() false) for "cancelled-count".
//        Pipe:   echoes each request as {message, index=i}.
//        Accumulate (client-streaming): reads all requests, then returns ONE response with
//                message = the request messages joined by "," and index = the request count
//                (e.g. def Accumulate(self, it, ctx): m=[r.message for r in it]; prep(ctx);
//                return echo_pb2.EchoResponse(message=",".join(m), index=len(m))).
//        Every RPC: if request metadata has x-test-meta=V, send initial metadata x-echo-meta=V and
//                trailing metadata x-trailer-meta=V.
//        Use ThreadPoolExecutor(max_workers>=128) and a >=16MB message limit.
//      Plaintext h2c:  python server.py --port 50051
//      TLS:            make a CA + a server cert with SAN DNS:localhost,IP:127.0.0.1 (openssl), then
//                      python server.py --port 50052 --cert server.pem --key server.key
//      SPKI pin (base64 SHA-256 of the leaf public key):
//        openssl x509 -in server.pem -pubkey -noout | openssl pkey -pubin -outform der \
//          | openssl dgst -sha256 -binary | openssl enc -base64
//
//   2) Run the test binary (hidden tests run when selected by tag):
//        GRPCCORE_INTEROP_TARGET=127.0.0.1:50051 GRPCCORE_INTEROP_PLAINTEXT=1 \
//          ./GrpcCoreNghttp2Tests "[Interop]"
//        GRPCCORE_INTEROP_TARGET=localhost:50052 GRPCCORE_INTEROP_CA=/tmp/grpcref/ca.pem \
//        GRPCCORE_INTEROP_SPKI=<base64 pin> GRPCCORE_INTEROP_UNTRUSTED_CA=/tmp/grpcref/other_ca.pem \
//          ./GrpcCoreNghttp2Tests "[Interop]"
//      GRPCCORE_INTEROP_SPKI and GRPCCORE_INTEROP_UNTRUSTED_CA are optional. TLS-only cases are skipped when
//      GRPCCORE_INTEROP_PLAINTEXT is set. Windows binary from WSL: pass the vars via WSLENV and give a
//      Windows path for the CA files (wslpath -w).
// ---------------------------------------------------------------------------------------------------

#include "CoreMinimal.h"
#include "TestHarness.h"

#include "GrpcCore/GrpcChannel.h"
#include "GrpcCore/GrpcError.h"
#include "GrpcCore/GrpcFraming.h"
#include "GrpcCore/GrpcResult.h"
#include "GrpcCore/GrpcStatus.h"
#include "GrpcCore/IGrpcTransport.h"

#include "Nghttp2/Nghttp2Transport.h"

#include "HAL/PlatformProcess.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "Containers/Ticker.h"
#include "Misc/FileHelper.h"

#include "echo.pb.h"
#include "echo.grpc.pb.h"

#include <catch2/catch_test_macros.hpp>

using namespace UE::Grpc;

namespace
{
	using grpc::test::v1::FEchoRequest;
	using grpc::test::v1::FEchoResponse;
	using grpc::test::v1::FEchoServiceStub;

	// Real-time pump: unlike the in-memory harness, deadlines and sockets need wall-clock time to pass.
	bool PumpRealtime(TFunctionRef<bool()> Predicate, double TimeoutSeconds)
	{
		double Last = FPlatformTime::Seconds();
		const double End = Last + TimeoutSeconds;
		while (!Predicate())
		{
			const double Now = FPlatformTime::Seconds();
			if (Now >= End)
			{
				return Predicate();
			}
			FTSTicker::GetCoreTicker().Tick(float(Now - Last));
			Last = Now;
			FPlatformProcess::Sleep(0.001f);
		}
		return true;
	}

	template <typename T>
	bool AwaitFuture(const TFuture<T>& Future, double TimeoutSeconds = 15.0)
	{
		return PumpRealtime([&Future]() { return Future.IsReady(); }, TimeoutSeconds);
	}

	struct FInteropEnv
	{
		FString Target;
		bool bPlaintext = false;
		FString CaPem;
		FString UntrustedCaPem;
		FString SpkiPin;

		bool IsConfigured() const { return !Target.IsEmpty(); }
		bool IsTls() const { return IsConfigured() && !bPlaintext; }
		bool HasCa() const { return !CaPem.IsEmpty(); }

		static FInteropEnv Read()
		{
			FInteropEnv Env;
			Env.Target = FPlatformMisc::GetEnvironmentVariable(TEXT("GRPCCORE_INTEROP_TARGET"));
			Env.bPlaintext = !FPlatformMisc::GetEnvironmentVariable(TEXT("GRPCCORE_INTEROP_PLAINTEXT")).IsEmpty();
			Env.SpkiPin = FPlatformMisc::GetEnvironmentVariable(TEXT("GRPCCORE_INTEROP_SPKI"));
			const FString CaPath = FPlatformMisc::GetEnvironmentVariable(TEXT("GRPCCORE_INTEROP_CA"));
			if (!CaPath.IsEmpty())
			{
				FFileHelper::LoadFileToString(Env.CaPem, *CaPath);
			}
			const FString OtherPath = FPlatformMisc::GetEnvironmentVariable(TEXT("GRPCCORE_INTEROP_UNTRUSTED_CA"));
			if (!OtherPath.IsEmpty())
			{
				FFileHelper::LoadFileToString(Env.UntrustedCaPem, *OtherPath);
			}
			return Env;
		}

		// A fresh channel (and so a fresh connection pool) over the REAL socket transport.
		TSharedRef<FGrpcChannel> MakeChannel(FGrpcConnectionPolicy Policy) const
		{
			Policy.bUsePlaintext = bPlaintext;
			FGrpcChannelParams Params;
			Params.Scheme = bPlaintext ? TEXT("http") : TEXT("https");
			Params.ConnectionPolicy = Policy;
			return FGrpcChannel::CreateWithTransport(Target, UE::Grpc::Nghttp2::FNghttp2Transport::Create(Policy), Params);
		}

		TSharedRef<FGrpcChannel> MakeChannel() const
		{
			FGrpcConnectionPolicy Policy;
			Policy.TrustedCaCertificatesPem = CaPem;
			return MakeChannel(Policy);
		}
	};

	FGrpcCallOptions WithDeadline(double Seconds)
	{
		FGrpcCallOptions Options;
		Options.Deadline = FTimespan::FromSeconds(Seconds);
		return Options;
	}

	// Unary Echo helper. Returns the result once resolved (fails the test on pump timeout).
	FGrpcResult<FEchoResponse> Echo(const TSharedRef<FGrpcChannel>& Channel, const FString& Message, const FGrpcCallOptions& Options)
	{
		FEchoServiceStub Stub(Channel);
		FEchoRequest Request;
		Request.Message = Message;
		TFuture<FGrpcResult<FEchoResponse>> Future = Stub.Echo(Request, Options);
		REQUIRE(AwaitFuture(Future));
		FGrpcResult<FEchoResponse> Result = Future.Get();
		if (Result.IsError())
		{
			UNSCOPED_INFO("Echo(" << TCHAR_TO_UTF8(*Message.Left(40)) << ") error: " << TCHAR_TO_UTF8(*Result.GetError().ToString()));
		}
		return Result;
	}
}

#define INTEROP_REQUIRE_ENV(Env) \
	const FInteropEnv Env = FInteropEnv::Read(); \
	if (!Env.IsConfigured()) { SKIP("GRPCCORE_INTEROP_TARGET not set"); }

TEST_CASE("GrpcCoreNghttp2Interop::Unary echo", "[.][Interop][GrpcCoreNghttp2Interop]")
{
	INTEROP_REQUIRE_ENV(Env)
	TSharedRef<FGrpcChannel> Channel = Env.MakeChannel();
	const FGrpcResult<FEchoResponse> Result = Echo(Channel, TEXT("hello interop"), WithDeadline(10.0));
	REQUIRE(Result.IsOk());
	CHECK(Result.GetResponse().Message == TEXT("hello interop"));
}

TEST_CASE("GrpcCoreNghttp2Interop::Server stream", "[.][Interop][GrpcCoreNghttp2Interop]")
{
	INTEROP_REQUIRE_ENV(Env)
	FEchoServiceStub Stub(Env.MakeChannel());
	FEchoRequest Request;
	Request.Message = TEXT("s");
	Request.Repeat = 25;
	TSharedPtr<FGrpcServerStreamCall<FEchoRequest, FEchoResponse>> Call = Stub.Stream(Request, WithDeadline(10.0));
	REQUIRE(Call.IsValid());
	TArray<int32> Indexes;
	Call->OnMessage().AddLambda([&Indexes](const FEchoResponse& R) { Indexes.Add(R.Index); });
	TFuture<FGrpcError> Complete = Call->OnComplete();
	REQUIRE(AwaitFuture(Complete));
	CHECK(Complete.Get().Status == EGrpcStatus::Ok);
	REQUIRE(Indexes.Num() == 25);
	for (int32 i = 0; i < Indexes.Num(); ++i)
	{
		CHECK(Indexes[i] == i);
	}
}

TEST_CASE("GrpcCoreNghttp2Interop::Bidi stream", "[.][Interop][GrpcCoreNghttp2Interop]")
{
	INTEROP_REQUIRE_ENV(Env)
	FEchoServiceStub Stub(Env.MakeChannel());
	TSharedPtr<FGrpcBidiStreamCall<FEchoRequest, FEchoResponse>> Call = Stub.Pipe(WithDeadline(10.0));
	REQUIRE(Call.IsValid());
	TArray<FString> Received;
	Call->OnMessage().AddLambda([&Received](const FEchoResponse& R) { Received.Add(R.Message); });

	// Ping-pong: each write is answered before the next is sent (proves the server sees messages
	// BEFORE the half-close, unlike the in-memory harness server).
	for (int32 i = 0; i < 3; ++i)
	{
		FEchoRequest Request;
		Request.Message = FString::Printf(TEXT("m%d"), i);
		REQUIRE(Call->Write(Request));
		REQUIRE(PumpRealtime([&]() { return Received.Num() == i + 1; }, 10.0));
	}
	Call->WritesDone();
	TFuture<FGrpcError> Complete = Call->OnComplete();
	REQUIRE(AwaitFuture(Complete));
	CHECK(Complete.Get().Status == EGrpcStatus::Ok);
	REQUIRE(Received.Num() == 3);
	CHECK(Received[0] == TEXT("m0"));
	CHECK(Received[2] == TEXT("m2"));
}

TEST_CASE("GrpcCoreNghttp2Interop::Client stream", "[.][Interop][GrpcCoreNghttp2Interop]")
{
	INTEROP_REQUIRE_ENV(Env)
	FEchoServiceStub Stub(Env.MakeChannel());
	TSharedPtr<FGrpcBidiStreamCall<FEchoRequest, FEchoResponse>> Call = Stub.Accumulate(WithDeadline(10.0));
	REQUIRE(Call.IsValid());
	TArray<FEchoResponse> Received;
	Call->OnMessage().AddLambda([&Received](const FEchoResponse& R) { Received.Add(R); });

	for (int32 i = 0; i < 4; ++i)
	{
		FEchoRequest Request;
		Request.Message = FString::Printf(TEXT("c%d"), i);
		REQUIRE(Call->Write(Request));
	}
	// The server must not answer before the client half-closes.
	PumpRealtime([&]() { return Received.Num() > 0; }, 0.3);
	CHECK(Received.Num() == 0);

	Call->WritesDone();
	TFuture<FGrpcError> Complete = Call->OnComplete();
	REQUIRE(AwaitFuture(Complete));
	CHECK(Complete.Get().Status == EGrpcStatus::Ok);
	REQUIRE(Received.Num() == 1);
	CHECK(Received[0].Message == TEXT("c0,c1,c2,c3"));
	CHECK(Received[0].Index == 4);
}

TEST_CASE("GrpcCoreNghttp2Interop::Metadata round trip", "[.][Interop][GrpcCoreNghttp2Interop]")
{
	INTEROP_REQUIRE_ENV(Env)
	TSharedRef<FGrpcChannel> Channel = Env.MakeChannel();

	// Request metadata + auth token reach the server.
	FGrpcCallOptions Options = WithDeadline(10.0);
	Options.Metadata.Add(TEXT("x-test-meta"), TEXT("hello-meta"));
	Options.AuthToken = TEXT("tok123");
	FGrpcResult<FEchoResponse> Result = Echo(Channel, TEXT("md:x-test-meta"), Options);
	REQUIRE(Result.IsOk());
	CHECK(Result.GetResponse().Message == TEXT("hello-meta"));
	Result = Echo(Channel, TEXT("md:authorization"), Options);
	REQUIRE(Result.IsOk());
	CHECK(Result.GetResponse().Message.EndsWith(TEXT("tok123")));

	// Response initial metadata + trailing metadata come back (raw stream: the typed API hides them).
	FGrpcCallOptions RawOptions = WithDeadline(10.0);
	RawOptions.Metadata.Add(TEXT("x-test-meta"), TEXT("round-trip"));
	TSharedRef<IGrpcClientStream> Stream = Channel->StartCall(TEXT("/grpc.test.v1.EchoService/Echo"), RawOptions);
	FGrpcMetadata Headers, Trailers;
	bool bHeaders = false, bClosed = false;
	EGrpcStatus Status = EGrpcStatus::Unknown;
	Stream->OnHeaders().BindLambda([&](const FGrpcMetadata& H) { Headers = H; bHeaders = true; });
	Stream->OnMessageBytes().BindLambda([](TArrayView<const uint8>) {});
	Stream->OnClosed().BindLambda([&](EGrpcStatus S, const FGrpcMetadata& T) { Status = S; Trailers = T; bClosed = true; });
	FEchoRequest Request;
	Request.Message = TEXT("raw");
	TArray<uint8> Payload, Framed;
	Request.SerializeToArray(Payload);
	EncodeFrame(MakeArrayView(Payload.GetData(), Payload.Num()), false, Framed);
	Stream->SendMessage(Framed);
	Stream->SendWritesDone();
	REQUIRE(PumpRealtime([&]() { return bClosed; }, 10.0));
	CHECK(Status == EGrpcStatus::Ok);
	CHECK(bHeaders);
	const FString* EchoMeta = Headers.Find(TEXT("x-echo-meta"));
	REQUIRE(EchoMeta != nullptr);
	CHECK(*EchoMeta == TEXT("round-trip"));
	const FString* TrailerMeta = Trailers.Find(TEXT("x-trailer-meta"));
	REQUIRE(TrailerMeta != nullptr);
	CHECK(*TrailerMeta == TEXT("round-trip"));
}

TEST_CASE("GrpcCoreNghttp2Interop::Error status with message", "[.][Interop][GrpcCoreNghttp2Interop]")
{
	INTEROP_REQUIRE_ENV(Env)
	TSharedRef<FGrpcChannel> Channel = Env.MakeChannel();
	FGrpcResult<FEchoResponse> Result = Echo(Channel, TEXT("error:5:widget not found"), WithDeadline(10.0));
	REQUIRE(Result.IsError());
	CHECK(Result.GetError().Status == EGrpcStatus::NotFound);
	CHECK(Result.GetError().Message == TEXT("widget not found"));

	// grpc-message is percent-encoded on the wire (reference server encodes '%' and non-ASCII).
	Result = Echo(Channel, TEXT("error:3:bad 100% caf\u00e9"), WithDeadline(10.0));
	REQUIRE(Result.IsError());
	CHECK(Result.GetError().Status == EGrpcStatus::InvalidArgument);
	CHECK(Result.GetError().Message == TEXT("bad 100% caf\u00e9"));

	// The connection survives an error status.
	Result = Echo(Channel, TEXT("after-error"), WithDeadline(10.0));
	CHECK(Result.IsOk());
}

TEST_CASE("GrpcCoreNghttp2Interop::Deadline exceeded", "[.][Interop][GrpcCoreNghttp2Interop]")
{
	INTEROP_REQUIRE_ENV(Env)
	TSharedRef<FGrpcChannel> Channel = Env.MakeChannel();
	const double Start = FPlatformTime::Seconds();
	FGrpcResult<FEchoResponse> Result = Echo(Channel, TEXT("sleep:3000"), WithDeadline(0.4));
	const double Elapsed = FPlatformTime::Seconds() - Start;
	REQUIRE(Result.IsError());
	CHECK(Result.GetError().Status == EGrpcStatus::DeadlineExceeded);
	CHECK(Elapsed < 2.0);

	// The connection stays usable after the cancelled RPC.
	Result = Echo(Channel, TEXT("still alive"), WithDeadline(10.0));
	REQUIRE(Result.IsOk());
	CHECK(Result.GetResponse().Message == TEXT("still alive"));
}

TEST_CASE("GrpcCoreNghttp2Interop::Cancellation", "[.][Interop][GrpcCoreNghttp2Interop]")
{
	INTEROP_REQUIRE_ENV(Env)
	TSharedRef<FGrpcChannel> Channel = Env.MakeChannel();
	auto CancelledCount = [&]() -> int32
	{
		FGrpcResult<FEchoResponse> R = Echo(Channel, TEXT("cancelled-count"), WithDeadline(10.0));
		REQUIRE(R.IsOk());
		return FCString::Atoi(*R.GetResponse().Message);
	};
	const int32 Before = CancelledCount();

	FEchoServiceStub Stub(Channel);
	FEchoRequest Request;
	Request.Message = TEXT("slow");
	Request.Repeat = 1000;
	TSharedPtr<FGrpcServerStreamCall<FEchoRequest, FEchoResponse>> Call = Stub.Stream(Request, WithDeadline(30.0));
	REQUIRE(Call.IsValid());
	int32 Messages = 0;
	Call->OnMessage().AddLambda([&Messages](const FEchoResponse&) { ++Messages; });
	TFuture<FGrpcError> Complete = Call->OnComplete();
	REQUIRE(PumpRealtime([&]() { return Messages >= 2; }, 10.0));
	Call->Cancel();
	REQUIRE(AwaitFuture(Complete));
	CHECK(Complete.Get().Status == EGrpcStatus::Cancelled);

	// The server observed the RST_STREAM (poll: it notices on its next 100ms loop).
	bool bServerSawCancel = false;
	for (int32 i = 0; i < 40 && !bServerSawCancel; ++i)
	{
		bServerSawCancel = CancelledCount() > Before;
		if (!bServerSawCancel)
		{
			PumpRealtime([]() { return false; }, 0.1);
		}
	}
	CHECK(bServerSawCancel);
}

TEST_CASE("GrpcCoreNghttp2Interop::Large messages cross frame and flow-control windows", "[.][Interop][GrpcCoreNghttp2Interop]")
{
	INTEROP_REQUIRE_ENV(Env)
	TSharedRef<FGrpcChannel> Channel = Env.MakeChannel();
	for (const int32 Size : { 20000, 70000, 1500000 })
	{
		// Position-dependent content so reordering/truncation cannot go unnoticed.
		FString Big;
		Big.Reserve(Size);
		for (int32 i = 0; i < Size; ++i)
		{
			Big.AppendChar(TCHAR('a' + (i * 7 + i / 251) % 26));
		}
		const FGrpcResult<FEchoResponse> Result = Echo(Channel, Big, WithDeadline(30.0));
		REQUIRE(Result.IsOk());
		CHECK(Result.GetResponse().Message.Len() == Size);
		CHECK(Result.GetResponse().Message == Big);
	}
}

TEST_CASE("GrpcCoreNghttp2Interop::Concurrent RPCs multiplex on one connection", "[.][Interop][GrpcCoreNghttp2Interop]")
{
	INTEROP_REQUIRE_ENV(Env)
	TSharedRef<FGrpcChannel> Channel = Env.MakeChannel();

	REQUIRE(Echo(Channel, TEXT("reset-peers"), WithDeadline(10.0)).IsOk());

	constexpr int32 Count = 64;
	FEchoServiceStub Stub(Channel);
	TArray<TFuture<FGrpcResult<FEchoResponse>>> Futures;
	const double Start = FPlatformTime::Seconds();
	for (int32 i = 0; i < Count; ++i)
	{
		FEchoRequest Request;
		Request.Message = FString::Printf(TEXT("sleep:%d"), 300 + i);
		Futures.Add(Stub.Echo(Request, WithDeadline(20.0)));
	}
	REQUIRE(PumpRealtime([&]() { for (const auto& F : Futures) { if (!F.IsReady()) { return false; } } return true; }, 20.0));
	const double Elapsed = FPlatformTime::Seconds() - Start;
	for (int32 i = 0; i < Count; ++i)
	{
		const FGrpcResult<FEchoResponse> R = Futures[i].Get();
		REQUIRE(R.IsOk());
		CHECK(R.GetResponse().Message == FString::Printf(TEXT("sleep:%d"), 300 + i));
	}
	// Serial would take ~64*0.33s = 21s; multiplexed is ~0.4s. Generous bound for loaded machines.
	CHECK(Elapsed < 5.0);

	const FGrpcResult<FEchoResponse> Peers = Echo(Channel, TEXT("peers"), WithDeadline(10.0));
	REQUIRE(Peers.IsOk());
	CHECK(Peers.GetResponse().Message == TEXT("1"));
}

TEST_CASE("GrpcCoreNghttp2Interop::TLS custom CA trusted", "[.][Interop][GrpcCoreNghttp2Interop][TLS]")
{
	INTEROP_REQUIRE_ENV(Env)
	if (!Env.IsTls() || !Env.HasCa()) { SKIP("needs TLS target + GRPCCORE_INTEROP_CA"); }
	const FGrpcResult<FEchoResponse> Result = Echo(Env.MakeChannel(), TEXT("tls ok"), WithDeadline(10.0));
	REQUIRE(Result.IsOk());
	CHECK(Result.GetResponse().Message == TEXT("tls ok"));
}

TEST_CASE("GrpcCoreNghttp2Interop::TLS matching SPKI pin accepted", "[.][Interop][GrpcCoreNghttp2Interop][TLS]")
{
	INTEROP_REQUIRE_ENV(Env)
	if (!Env.IsTls() || !Env.HasCa() || Env.SpkiPin.IsEmpty()) { SKIP("needs TLS + CA + GRPCCORE_INTEROP_SPKI"); }
	FGrpcConnectionPolicy Policy;
	Policy.TrustedCaCertificatesPem = Env.CaPem;
	Policy.PinnedSpkiSha256.Add(Env.SpkiPin);
	const FGrpcResult<FEchoResponse> Result = Echo(Env.MakeChannel(Policy), TEXT("pinned"), WithDeadline(10.0));
	REQUIRE(Result.IsOk());
	CHECK(Result.GetResponse().Message == TEXT("pinned"));
}

TEST_CASE("GrpcCoreNghttp2Interop::TLS SPKI pin mismatch rejected", "[.][Interop][GrpcCoreNghttp2Interop][TLS]")
{
	INTEROP_REQUIRE_ENV(Env)
	if (!Env.IsTls() || !Env.HasCa()) { SKIP("needs TLS target + GRPCCORE_INTEROP_CA"); }
	FGrpcConnectionPolicy Policy;
	Policy.TrustedCaCertificatesPem = Env.CaPem;
	Policy.PinnedSpkiSha256.Add(TEXT("AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA="));
	const FGrpcResult<FEchoResponse> Result = Echo(Env.MakeChannel(Policy), TEXT("must not arrive"), WithDeadline(8.0));
	REQUIRE(Result.IsError());
	CHECK(Result.GetError().Status == EGrpcStatus::Unavailable);
}

TEST_CASE("GrpcCoreNghttp2Interop::TLS untrusted CA rejected", "[.][Interop][GrpcCoreNghttp2Interop][TLS]")
{
	INTEROP_REQUIRE_ENV(Env)
	if (!Env.IsTls()) { SKIP("needs TLS target"); }

	// (a) Only the engine system roots: the self-signed test CA must not be trusted.
	{
		FGrpcConnectionPolicy Policy;
		const FGrpcResult<FEchoResponse> Result = Echo(Env.MakeChannel(Policy), TEXT("must not arrive"), WithDeadline(8.0));
		REQUIRE(Result.IsError());
		CHECK(Result.GetError().Status == EGrpcStatus::Unavailable);
	}
	// (b) An unrelated extra CA does not help either.
	if (!Env.UntrustedCaPem.IsEmpty())
	{
		FGrpcConnectionPolicy Policy;
		Policy.TrustedCaCertificatesPem = Env.UntrustedCaPem;
		const FGrpcResult<FEchoResponse> Result = Echo(Env.MakeChannel(Policy), TEXT("must not arrive"), WithDeadline(8.0));
		REQUIRE(Result.IsError());
		CHECK(Result.GetError().Status == EGrpcStatus::Unavailable);
	}
}
