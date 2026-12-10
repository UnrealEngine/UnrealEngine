// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GrpcCore/Loopback/GrpcLoopbackTransport.h"

namespace UE::Grpc
{
// ---------------------------------------------------------------------------------------------------
// FGrpcLoopbackStream
// ---------------------------------------------------------------------------------------------------

FGrpcLoopbackStream::FGrpcLoopbackStream(const FString& InAuthority, const FString& InScheme, const FString& InPath, const FGrpcMetadata& InRequestHeaders)
	: Authority(InAuthority)
	, Scheme(InScheme)
	, Path(InPath)
	, RequestHeaders(InRequestHeaders)
{
}

FGrpcLoopbackStream::~FGrpcLoopbackStream() = default;

void FGrpcLoopbackStream::DeferToNextTick(TFunction<void()> Work)
{
	// Capture a strong ref so the stream stays alive until its deferred work runs (the call layer may
	// have already dropped its handle after WritesDone). The captured ref is released when the one-shot
	// ticker delegate is destroyed.
	TSharedRef<FGrpcLoopbackStream, ESPMode::ThreadSafe> StrongSelf = StaticCastSharedRef<FGrpcLoopbackStream>(AsShared());
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
		[StrongSelf, Work = MoveTemp(Work)](float /*DeltaTime*/) -> bool
		{
			Work();
			return false; // run exactly once
		}));
}

bool FGrpcLoopbackStream::SendMessage(TArrayView<const uint8> FramedBytes)
{
	if (!bOpen)
	{
		return false;
	}
	SentMessages.Emplace(TArray<uint8>(FramedBytes.GetData(), FramedBytes.Num()));
	return true;
}

void FGrpcLoopbackStream::SendWritesDone()
{
	bWritesDone = true;
}

void FGrpcLoopbackStream::Cancel()
{
	if (!bOpen)
	{
		return;
	}
	bCancelled = true;
	bOpen = false;

	// Deliver the Cancelled close asynchronously, mirroring a real RST_STREAM round-trip.
	DeferToNextTick([this]()
	{
		if (!bClosedDelivered)
		{
			bClosedDelivered = true;
			OnClosedDelegate.ExecuteIfBound(EGrpcStatus::Cancelled, FGrpcMetadata());
		}
	});
}

void FGrpcLoopbackStream::PushResponseHeaders(const FGrpcMetadata& Headers)
{
	FGrpcMetadata HeadersCopy = Headers;
	DeferToNextTick([this, HeadersCopy = MoveTemp(HeadersCopy)]()
	{
		if (!bCancelled)
		{
			OnHeadersDelegate.ExecuteIfBound(HeadersCopy);
		}
	});
}

void FGrpcLoopbackStream::PushResponseMessage(TArrayView<const uint8> FramedBytes)
{
	TArray<uint8> Copy(FramedBytes.GetData(), FramedBytes.Num());
	DeferToNextTick([this, Copy = MoveTemp(Copy)]()
	{
		if (!bCancelled)
		{
			OnMessageBytesDelegate.ExecuteIfBound(MakeArrayView(Copy.GetData(), Copy.Num()));
		}
	});
}

void FGrpcLoopbackStream::PushClose(EGrpcStatus Status, const FGrpcMetadata& Trailers)
{
	FGrpcMetadata TrailersCopy = Trailers;
	DeferToNextTick([this, Status, TrailersCopy = MoveTemp(TrailersCopy)]()
	{
		if (!bClosedDelivered && !bCancelled)
		{
			bClosedDelivered = true;
			bOpen = false;
			OnClosedDelegate.ExecuteIfBound(Status, TrailersCopy);
		}
	});
}

// ---------------------------------------------------------------------------------------------------
// FGrpcLoopbackTransport
// ---------------------------------------------------------------------------------------------------

TSharedRef<FGrpcLoopbackTransport> FGrpcLoopbackTransport::Create()
{
	return MakeShared<FGrpcLoopbackTransport>();
}

void FGrpcLoopbackTransport::SetHandler(FHandler Handler)
{
	CatchAllHandler = MoveTemp(Handler);
}

void FGrpcLoopbackTransport::SetHandlerForPath(const FString& Path, FHandler Handler)
{
	PathHandlers.Add(Path, MoveTemp(Handler));
}

TSharedRef<IGrpcClientStream> FGrpcLoopbackTransport::StartStream(const FString& Authority, const FString& Scheme, const FString& Path, const FGrpcMetadata& RequestHeaders)
{
	TSharedRef<FGrpcLoopbackStream> Stream = MakeShared<FGrpcLoopbackStream>(Authority, Scheme, Path, RequestHeaders);

	FHandler Handler;
	if (FHandler* Found = PathHandlers.Find(Path))
	{
		Handler = *Found;
	}
	else if (CatchAllHandler)
	{
		Handler = CatchAllHandler;
	}

	if (Handler)
	{
		// Invoke the handler on the next tick so the caller has the stream in hand (and bound its
		// delegates) before the "server" begins driving it.
		FGrpcMetadata HeadersCopy = RequestHeaders;
		FString PathCopy = Path;
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
			[Stream, Handler = MoveTemp(Handler), HeadersCopy = MoveTemp(HeadersCopy), PathCopy = MoveTemp(PathCopy)](float /*DeltaTime*/) -> bool
			{
				Handler(PathCopy, HeadersCopy, Stream);
				return false;
			}));
	}

	return Stream;
}

// ---------------------------------------------------------------------------------------------------
// FGrpcLoopbackTransportFactory
// ---------------------------------------------------------------------------------------------------

TSharedRef<FGrpcLoopbackTransportFactory> FGrpcLoopbackTransportFactory::Create()
{
	return MakeShared<FGrpcLoopbackTransportFactory>();
}
}
