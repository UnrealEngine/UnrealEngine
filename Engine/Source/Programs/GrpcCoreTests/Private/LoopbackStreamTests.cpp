// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// End-to-end SERVER-STREAMING RPC over the in-memory loopback transport, driven through the
// generated grpc.test.v1::FEchoServiceStub::Stream stub.
//
// The "server" handler emits N framed FEchoResponse messages (one per requested repeat) and
// then a grpc-status trailer. The FGrpcServerStreamCall delivers each message via its
// OnMessage() multicast delegate and resolves OnComplete() with the final FGrpcError when the
// stream closes. Async delivery is pumped through the FTSTicker. A non-OK completion path and
// mid-stream Cancel() are also covered.

#include "CoreMinimal.h"
#include "TestHarness.h"

#include "GrpcCore/GrpcCallOptions.h"
#include "GrpcCore/GrpcChannel.h"
#include "GrpcCore/GrpcError.h"
#include "GrpcCore/GrpcFraming.h"
#include "GrpcCore/GrpcHeaders.h"
#include "GrpcCore/GrpcStatus.h"
#include "GrpcCore/Loopback/GrpcLoopbackTransport.h"

#include "GrpcTestUtils.h"
#include "TestWorkerThread.h"

#include "echo.pb.h"
#include "echo.grpc.pb.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>

using namespace UE::Grpc;

namespace
{
	using grpc::test::v1::FEchoRequest;
	using grpc::test::v1::FEchoResponse;
	using grpc::test::v1::FEchoServiceStub;

	template <typename T>
	TArray<uint8> Frame(const T& Message)
	{
		TArray<uint8> Payload;
		Message.SerializeToArray(Payload);
		TArray<uint8> Out;
		UE::Grpc::EncodeFrame(MakeArrayView(Payload.GetData(), Payload.Num()), false, Out);
		return Out;
	}

	template <typename T>
	bool ParseFramed(const TArray<uint8>& Framed, T& Out)
	{
		FGrpcFrameReader Reader;
		Reader.Append(MakeArrayView(Framed.GetData(), Framed.Num()));
		FGrpcFrame F;
		return Reader.NextFrame(F) && Out.ParseFromArray(F.Payload);
	}

	FGrpcMetadata StatusTrailers(EGrpcStatus Status)
	{
		FGrpcMetadata Trailers;
		Trailers.Set(UE::Grpc::Header_GrpcStatus, FString::FromInt(static_cast<int32>(Status)));
		return Trailers;
	}
}

TEST_CASE("GrpcCore::Loopback::ServerStream delivers N messages then an OK trailer", "[GrpcCore][Loopback][Stream][MustPass]")
{
	TSharedRef<FGrpcLoopbackTransport> Transport = FGrpcLoopbackTransport::Create();

	Transport->SetHandlerForPath(TEXT("/grpc.test.v1.EchoService/Stream"),
		[](const FString& Path, const FGrpcMetadata& Headers, TSharedRef<FGrpcLoopbackStream> Stream)
		{
			// No REQUIRE here: the handler runs inside a ticker-dispatched call, where a thrown test failure would
			// unwind through the engine ticker. CHECK, then fail the call (the test thread's checks then fail).
			const TArray<TArray<uint8>>& Sent = Stream->GetSentMessages();
			CHECK(Sent.Num() == 1);

			FEchoRequest Req;
			const bool bParsed = Sent.Num() == 1 && ParseFramed(Sent[0], Req);
			CHECK(bParsed);
			if (!bParsed)
			{
				Stream->PushClose(EGrpcStatus::Internal, StatusTrailers(EGrpcStatus::Internal));
				return;
			}
			const int32 Count = Req.Repeat;

			Stream->PushResponseHeaders(FGrpcMetadata());
			for (int32 i = 0; i < Count; ++i)
			{
				FEchoResponse Resp;
				Resp.Message = FString::Printf(TEXT("%s-%d"), *Req.Message, i);
				Resp.Index = i;
				Stream->PushResponseMessage(Frame(Resp));
			}
			Stream->PushClose(EGrpcStatus::Ok, StatusTrailers(EGrpcStatus::Ok));
		});

	TSharedRef<FGrpcChannel> Channel = FGrpcChannel::CreateWithTransport(TEXT("loopback.test"), Transport);
	FEchoServiceStub Stub(Channel);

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
	REQUIRE(GrpcTest::PumpUntilReady(Complete));

	const FGrpcError Final = Complete.Get();
	CHECK(Final.Status == EGrpcStatus::Ok);

	REQUIRE(Received.Num() == 3);
	CHECK(Received[0] == TEXT("tick-0"));
	CHECK(Received[1] == TEXT("tick-1"));
	CHECK(Received[2] == TEXT("tick-2"));
	CHECK_FALSE(Call->IsActive());
}

TEST_CASE("GrpcCore::Loopback::ServerStream surfaces a non-OK completion", "[GrpcCore][Loopback][Stream][MustPass]")
{
	TSharedRef<FGrpcLoopbackTransport> Transport = FGrpcLoopbackTransport::Create();

	Transport->SetHandlerForPath(TEXT("/grpc.test.v1.EchoService/Stream"),
		[](const FString& Path, const FGrpcMetadata& Headers, TSharedRef<FGrpcLoopbackStream> Stream)
		{
			// Deliver one message, then fail the stream.
			Stream->PushResponseHeaders(FGrpcMetadata());

			FEchoResponse Resp;
			Resp.Message = TEXT("partial");
			Resp.Index = 0;
			Stream->PushResponseMessage(Frame(Resp));

			FGrpcMetadata Trailers = StatusTrailers(EGrpcStatus::Unavailable);
			Trailers.Set(UE::Grpc::Header_GrpcMessage, UE::Grpc::PercentEncodeGrpcMessage(TEXT("backend gone")));
			Stream->PushClose(EGrpcStatus::Unavailable, Trailers);
		});

	TSharedRef<FGrpcChannel> Channel = FGrpcChannel::CreateWithTransport(TEXT("loopback.test"), Transport);
	FEchoServiceStub Stub(Channel);

	FEchoRequest Request;
	Request.Message = TEXT("go");
	Request.Repeat = 1;

	TSharedPtr<FGrpcServerStreamCall<FEchoRequest, FEchoResponse>> Call = Stub.Stream(Request);
	REQUIRE(Call.IsValid());

	int32 MessageCount = 0;
	Call->OnMessage().AddLambda([&MessageCount](const FEchoResponse&) { ++MessageCount; });

	TFuture<FGrpcError> Complete = Call->OnComplete();
	REQUIRE(GrpcTest::PumpUntilReady(Complete));

	const FGrpcError Final = Complete.Get();
	CHECK(MessageCount == 1);                         // the pre-failure message was delivered
	CHECK(Final.Status == EGrpcStatus::Unavailable);
	CHECK(Final.Message == TEXT("backend gone"));
}

TEST_CASE("GrpcCore::Loopback::ServerStream Cancel completes as Cancelled", "[GrpcCore][Loopback][Stream][MustPass]")
{
	TSharedRef<FGrpcLoopbackTransport> Transport = FGrpcLoopbackTransport::Create();

	// Handler only sends headers and never closes — the client cancels instead.
	Transport->SetHandlerForPath(TEXT("/grpc.test.v1.EchoService/Stream"),
		[](const FString& Path, const FGrpcMetadata& Headers, TSharedRef<FGrpcLoopbackStream> Stream)
		{
			Stream->PushResponseHeaders(FGrpcMetadata());
		});

	TSharedRef<FGrpcChannel> Channel = FGrpcChannel::CreateWithTransport(TEXT("loopback.test"), Transport);
	FEchoServiceStub Stub(Channel);

	FEchoRequest Request;
	Request.Message = TEXT("forever");
	Request.Repeat = 0;

	TSharedPtr<FGrpcServerStreamCall<FEchoRequest, FEchoResponse>> Call = Stub.Stream(Request);
	REQUIRE(Call.IsValid());

	TFuture<FGrpcError> Complete = Call->OnComplete();

	// Let the handler run (sends headers), then cancel from the client side.
	GrpcTest::TickOnce();
	GrpcTest::TickOnce();
	Call->Cancel();

	REQUIRE(GrpcTest::PumpUntilReady(Complete));
	CHECK(Complete.Get().Status == EGrpcStatus::Cancelled);
}

TEST_CASE("GrpcCore::Loopback releasing an active server-stream or bidi call without Cancel cancels it", "[GrpcCore][Loopback][Stream][MustPass]")
{
	TSharedRef<FGrpcLoopbackTransport> Transport = FGrpcLoopbackTransport::Create();

	// Handlers only send headers and never close.
	TArray<TSharedRef<FGrpcLoopbackStream>> ServerStreams;
	auto OpenForever = [&ServerStreams](const FString& Path, const FGrpcMetadata& Headers, TSharedRef<FGrpcLoopbackStream> Stream)
	{
		ServerStreams.Add(Stream);
		Stream->PushResponseHeaders(FGrpcMetadata());
	};
	Transport->SetHandlerForPath(TEXT("/grpc.test.v1.EchoService/Stream"), OpenForever);
	Transport->SetHandlerForPath(TEXT("/grpc.test.v1.EchoService/Pipe"), OpenForever);

	TSharedRef<FGrpcChannel> Channel = FGrpcChannel::CreateWithTransport(TEXT("loopback.test"), Transport);
	FEchoServiceStub Stub(Channel);

	FEchoRequest Request;
	Request.Message = TEXT("forever");
	TSharedPtr<FGrpcServerStreamCall<FEchoRequest, FEchoResponse>> StreamCall = Stub.Stream(Request);
	REQUIRE(StreamCall.IsValid());
	TFuture<FGrpcError> StreamDone = StreamCall->OnComplete();
	TSharedPtr<FGrpcBidiStreamCall<FEchoRequest, FEchoResponse>> BidiCall =
		MakeBidiStreamCall<FEchoRequest, FEchoResponse>(Channel, TEXT("/grpc.test.v1.EchoService/Pipe"), FGrpcCallOptions());
	REQUIRE(BidiCall.IsValid());
	TFuture<FGrpcError> BidiDone = BidiCall->OnComplete();

	GrpcTest::TickOnce();
	GrpcTest::TickOnce();
	REQUIRE(ServerStreams.Num() == 2);
	REQUIRE_FALSE(StreamDone.IsReady());
	REQUIRE_FALSE(BidiDone.IsReady());

	// Released without Cancel (on the completion context): no broken promise; both complete Cancelled now and
	// their streams are cancelled.
	StreamCall.Reset();
	BidiCall.Reset();
	REQUIRE(StreamDone.IsReady());
	REQUIRE(BidiDone.IsReady());
	CHECK(StreamDone.Get().Status == EGrpcStatus::Cancelled);
	CHECK(BidiDone.Get().Status == EGrpcStatus::Cancelled);
	CHECK(ServerStreams[0]->WasCancelled());
	CHECK(ServerStreams[1]->WasCancelled());
}

namespace
{
	// Frames Message with the compressed flag set (the payload itself is left uncompressed: no codec exists).
	template <typename T>
	TArray<uint8> FrameCompressedFlag(const T& Message)
	{
		TArray<uint8> Payload;
		Message.SerializeToArray(Payload);
		TArray<uint8> Out;
		UE::Grpc::EncodeFrame(MakeArrayView(Payload.GetData(), Payload.Num()), /*bCompressed*/ true, Out);
		return Out;
	}

	// A frame header announcing 10 payload bytes followed by only 3 of them.
	const uint8 TruncatedFrame[] = { 0, 0x00, 0x00, 0x00, 0x0A, 1, 2, 3 };
}

TEST_CASE("GrpcCore::Loopback::ServerStream ending with a truncated message completes Internal", "[GrpcCore][Loopback][Stream][MustPass]")
{
	TSharedRef<FGrpcLoopbackTransport> Transport = FGrpcLoopbackTransport::Create();
	Transport->SetHandlerForPath(TEXT("/grpc.test.v1.EchoService/Stream"),
		[](const FString& Path, const FGrpcMetadata& Headers, TSharedRef<FGrpcLoopbackStream> Stream)
		{
			Stream->PushResponseHeaders(FGrpcMetadata());
			FEchoResponse Resp;
			Resp.Message = TEXT("whole");
			Stream->PushResponseMessage(Frame(Resp));
			Stream->PushResponseMessage(MakeArrayView(TruncatedFrame, UE_ARRAY_COUNT(TruncatedFrame)));
			Stream->PushClose(EGrpcStatus::Ok, StatusTrailers(EGrpcStatus::Ok));
		});

	TSharedRef<FGrpcChannel> Channel = FGrpcChannel::CreateWithTransport(TEXT("loopback.test"), Transport);
	FEchoServiceStub Stub(Channel);
	FEchoRequest Request;
	Request.Message = TEXT("go");
	TSharedPtr<FGrpcServerStreamCall<FEchoRequest, FEchoResponse>> Call = Stub.Stream(Request);
	REQUIRE(Call.IsValid());
	int32 MessageCount = 0;
	Call->OnMessage().AddLambda([&MessageCount](const FEchoResponse&) { ++MessageCount; });

	TFuture<FGrpcError> Complete = Call->OnComplete();
	REQUIRE(GrpcTest::PumpUntilReady(Complete));
	CHECK(MessageCount == 1);
	CHECK(Complete.Get().Status == EGrpcStatus::Internal);
	CHECK(Complete.Get().Message == TEXT("stream ended with an incomplete message"));
}

TEST_CASE("GrpcCore::Loopback::Bidi ending with a truncated message completes Internal", "[GrpcCore][Loopback][Stream][MustPass]")
{
	TSharedRef<FGrpcLoopbackTransport> Transport = FGrpcLoopbackTransport::Create();
	Transport->SetHandlerForPath(TEXT("/grpc.test.v1.EchoService/Pipe"),
		[](const FString& Path, const FGrpcMetadata& Headers, TSharedRef<FGrpcLoopbackStream> Stream)
		{
			Stream->PushResponseHeaders(FGrpcMetadata());
			Stream->PushResponseMessage(MakeArrayView(TruncatedFrame, UE_ARRAY_COUNT(TruncatedFrame)));
			Stream->PushClose(EGrpcStatus::Ok, StatusTrailers(EGrpcStatus::Ok));
		});

	TSharedRef<FGrpcChannel> Channel = FGrpcChannel::CreateWithTransport(TEXT("loopback.test"), Transport);
	TSharedPtr<FGrpcBidiStreamCall<FEchoRequest, FEchoResponse>> Call =
		MakeBidiStreamCall<FEchoRequest, FEchoResponse>(Channel, TEXT("/grpc.test.v1.EchoService/Pipe"), FGrpcCallOptions());
	REQUIRE(Call.IsValid());
	Call->WritesDone();

	TFuture<FGrpcError> Complete = Call->OnComplete();
	REQUIRE(GrpcTest::PumpUntilReady(Complete));
	CHECK(Complete.Get().Status == EGrpcStatus::Internal);
	CHECK(Complete.Get().Message == TEXT("stream ended with an incomplete message"));
}

TEST_CASE("GrpcCore::Loopback::ServerStream and Bidi reject a compressed frame and cancel the stream", "[GrpcCore][Loopback][Stream][MustPass]")
{
	TSharedRef<FGrpcLoopbackTransport> Transport = FGrpcLoopbackTransport::Create();
	TArray<TSharedRef<FGrpcLoopbackStream>> ServerStreams;
	auto SendCompressed = [&ServerStreams](const FString& Path, const FGrpcMetadata& Headers, TSharedRef<FGrpcLoopbackStream> Stream)
	{
		ServerStreams.Add(Stream);
		FEchoResponse Resp;
		Resp.Message = TEXT("looks compressed");
		Stream->PushResponseHeaders(FGrpcMetadata());
		Stream->PushResponseMessage(FrameCompressedFlag(Resp));
		Stream->PushClose(EGrpcStatus::Ok, StatusTrailers(EGrpcStatus::Ok));
	};
	Transport->SetHandlerForPath(TEXT("/grpc.test.v1.EchoService/Stream"), SendCompressed);
	Transport->SetHandlerForPath(TEXT("/grpc.test.v1.EchoService/Pipe"), SendCompressed);

	TSharedRef<FGrpcChannel> Channel = FGrpcChannel::CreateWithTransport(TEXT("loopback.test"), Transport);
	FEchoServiceStub Stub(Channel);
	FEchoRequest Request;
	Request.Message = TEXT("go");
	TSharedPtr<FGrpcServerStreamCall<FEchoRequest, FEchoResponse>> StreamCall = Stub.Stream(Request);
	REQUIRE(StreamCall.IsValid());
	int32 MessageCount = 0;
	StreamCall->OnMessage().AddLambda([&MessageCount](const FEchoResponse&) { ++MessageCount; });
	TSharedPtr<FGrpcBidiStreamCall<FEchoRequest, FEchoResponse>> BidiCall =
		MakeBidiStreamCall<FEchoRequest, FEchoResponse>(Channel, TEXT("/grpc.test.v1.EchoService/Pipe"), FGrpcCallOptions());
	REQUIRE(BidiCall.IsValid());
	BidiCall->OnMessage().AddLambda([&MessageCount](const FEchoResponse&) { ++MessageCount; });
	BidiCall->WritesDone();

	TFuture<FGrpcError> StreamDone = StreamCall->OnComplete();
	TFuture<FGrpcError> BidiDone = BidiCall->OnComplete();
	REQUIRE(GrpcTest::PumpUntilReady(StreamDone));
	REQUIRE(GrpcTest::PumpUntilReady(BidiDone));
	CHECK(MessageCount == 0);
	CHECK(StreamDone.Get().Status == EGrpcStatus::Internal);
	CHECK(StreamDone.Get().Message == TEXT("compressed message received without grpc-encoding"));
	CHECK(BidiDone.Get().Status == EGrpcStatus::Internal);
	CHECK(BidiDone.Get().Message == TEXT("compressed message received without grpc-encoding"));
	REQUIRE(ServerStreams.Num() == 2);
	CHECK(ServerStreams[0]->WasCancelled());
	CHECK(ServerStreams[1]->WasCancelled());
}

TEST_CASE("GrpcCore::Loopback::ServerStream and Bidi started off the completion context deliver every message to a handler bound before the start", "[GrpcCore][Loopback][Stream][MustPass]")
{
	if (!FPlatformProcess::SupportsMultithreading())
	{
		SKIP("needs a worker thread");
	}
	// The server answers as soon as the stream starts (before any client write), so the messages can be delivered
	// before a factory caller on another thread gets to bind OnMessage() on the returned call.
	TSharedRef<FGrpcLoopbackTransport> Transport = FGrpcLoopbackTransport::Create();
	auto SendThree = [](const FString& Path, const FGrpcMetadata& Headers, TSharedRef<FGrpcLoopbackStream> Stream)
	{
		Stream->PushResponseHeaders(FGrpcMetadata());
		for (int32 Index = 0; Index < 3; ++Index)
		{
			FEchoResponse Resp;
			Resp.Index = Index;
			Stream->PushResponseMessage(Frame(Resp));
		}
		Stream->PushClose(EGrpcStatus::Ok, StatusTrailers(EGrpcStatus::Ok));
	};
	Transport->SetHandlerForPath(TEXT("/grpc.test.v1.EchoService/Stream"), SendThree);
	Transport->SetHandlerForPath(TEXT("/grpc.test.v1.EchoService/Pipe"), SendThree);
	TSharedRef<FGrpcChannel> Channel = FGrpcChannel::CreateWithTransport(TEXT("loopback.test"), Transport);

	// The handlers run on the completion context (the game thread); the worker only creates the calls, then binds a
	// second handler late, after the game thread delivered everything (such a binding misses the messages).
	TArray<int32> StreamIndices;
	TArray<int32> BidiIndices;
	TSharedPtr<FGrpcServerStreamCall<FEchoRequest, FEchoResponse>> StreamCall;
	TSharedPtr<FGrpcBidiStreamCall<FEchoRequest, FEchoResponse>> BidiCall;
	std::atomic<bool> bCreated{false};
	std::atomic<bool> bDelivered{false};
	std::atomic<int32> LateMessages{0};
	TFuture<void> Worker = UE::Grpc::TestThreads::RunOnTestThread(
		[&Channel, &StreamIndices, &BidiIndices, &StreamCall, &BidiCall, &bCreated, &bDelivered, &LateMessages]()
		{
			FEchoRequest Request;
			StreamCall = MakeServerStreamCall<FEchoRequest, FEchoResponse>(Channel, TEXT("/grpc.test.v1.EchoService/Stream"), Request,
				FGrpcCallOptions(), [&StreamIndices](const FEchoResponse& Resp) { StreamIndices.Add(Resp.Index); });
			BidiCall = MakeBidiStreamCall<FEchoRequest, FEchoResponse>(Channel, TEXT("/grpc.test.v1.EchoService/Pipe"),
				FGrpcCallOptions(), [&BidiIndices](const FEchoResponse& Resp) { BidiIndices.Add(Resp.Index); });
			BidiCall->WritesDone();
			bCreated = true;
			const double End = FPlatformTime::Seconds() + 10.0;
			while (!bDelivered.load() && FPlatformTime::Seconds() < End)
			{
				FPlatformProcess::Sleep(0.001f);
			}
			StreamCall->OnMessage().AddLambda([&LateMessages](const FEchoResponse&) { ++LateMessages; });
			BidiCall->OnMessage().AddLambda([&LateMessages](const FEchoResponse&) { ++LateMessages; });
		});
	const double End = FPlatformTime::Seconds() + 10.0;
	while (!bCreated.load() && FPlatformTime::Seconds() < End)
	{
		FPlatformProcess::Sleep(0.001f);
	}
	const bool bWasCreated = bCreated.load();
	bool bStreamDone = false;
	bool bBidiDone = false;
	TFuture<FGrpcError> StreamDone;
	TFuture<FGrpcError> BidiDone;
	if (bWasCreated)
	{
		StreamDone = StreamCall->OnComplete();
		BidiDone = BidiCall->OnComplete();
		bStreamDone = GrpcTest::PumpUntilReady(StreamDone);
		bBidiDone = GrpcTest::PumpUntilReady(BidiDone);
	}
	bDelivered = true; // also releases the worker when the calls were not created
	Worker.Wait();
	REQUIRE(bWasCreated);
	REQUIRE(bStreamDone);
	REQUIRE(bBidiDone);
	CHECK(StreamDone.Get().Status == EGrpcStatus::Ok);
	CHECK(BidiDone.Get().Status == EGrpcStatus::Ok);
	CHECK(StreamIndices == TArray<int32>({0, 1, 2}));
	CHECK(BidiIndices == TArray<int32>({0, 1, 2}));
	CHECK(LateMessages.load() == 0);
}
