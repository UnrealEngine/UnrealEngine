// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Nghttp2/Nghttp2Stream.h"
#include "GrpcCore/GrpcCoreModule.h"
#include "Nghttp2/Nghttp2Connection.h"
#include "GrpcCore/GrpcHeaders.h"
#include "GrpcCore/GrpcError.h"
#include "GrpcCoreNghttp2/GrpcCoreNghttp2Module.h"

namespace UE::Grpc::Nghttp2
{

FNghttp2Stream::FNghttp2Stream(const FGrpcMetadata& InRequestHeaders)
	: RequestHeaders(InRequestHeaders)
{
}

FNghttp2Stream::~FNghttp2Stream() = default;

void FNghttp2Stream::Bind(const TSharedRef<FNghttp2Connection, ESPMode::ThreadSafe>& InOwner, int32 InStreamId)
{
	OwnerConnection = InOwner;
	StreamId = InStreamId;
}

bool FNghttp2Stream::SendMessage(TArrayView<const uint8> FramedBytes)
{
	if (bClosed || bWritesDone)
	{
		return false;
	}
	return SendMessage(TArray<uint8>(FramedBytes.GetData(), FramedBytes.Num()));
}

bool FNghttp2Stream::SendMessage(TArray<uint8>&& FramedBytes)
{
	LLM_SCOPE_BYTAG(GrpcCore);
	if (bClosed || bWritesDone)
	{
		return false;
	}

	OutboundFrames.Emplace(MoveTemp(FramedBytes));

	// Re-arm the (possibly deferred) data provider so nghttp2 pulls the newly queued bytes.
	if (TSharedPtr<FNghttp2Connection, ESPMode::ThreadSafe> Owner = OwnerConnection.Pin())
	{
		Owner->ResumeStreamData(StreamId);
	}
	return true;
}

void FNghttp2Stream::SendWritesDone()
{
	if (bClosed || bWritesDone)
	{
		return;
	}
	bWritesDone = true;

	// Re-arm so the data provider can emit NGHTTP2_DATA_FLAG_EOF (clean half-close) on its next read.
	if (TSharedPtr<FNghttp2Connection, ESPMode::ThreadSafe> Owner = OwnerConnection.Pin())
	{
		Owner->ResumeStreamData(StreamId);
	}
}

void FNghttp2Stream::Cancel()
{
	if (bClosed || bCancelRequested)
	{
		return;
	}
	bCancelRequested = true;

	// Issue RST_STREAM(CANCEL). OnClosed(Cancelled) is delivered exactly once through the connection's
	// normal on_stream_close path (mapped to Cancelled for NGHTTP2_CANCEL).
	if (TSharedPtr<FNghttp2Connection, ESPMode::ThreadSafe> Owner = OwnerConnection.Pin())
	{
		if (StreamId < 0)
		{
			Owner->CancelPendingStream(this);
		}
		else
		{
			Owner->ResetStream(StreamId, NGHTTP2_CANCEL);
			if (!bClosed && !Owner->IsReady())
			{
				// The connection is still connecting: the reset (nghttp2 drops the unsent request HEADERS) cannot
				// reach the server before the connect completes or times out, so close locally now. The connection
				// keeps the stream in its map until nghttp2 closes it; that later close is ignored (bClosed).
				OnStreamClosed(NGHTTP2_CANCEL);
			}
		}
	}
	else if (!bClosed)
	{
		// Connection already gone: synthesize the close so the call layer is not orphaned.
		bClosed = true;
		OnClosedDelegate.ExecuteIfBound(EGrpcStatus::Cancelled, FGrpcMetadata());
	}
}

void FNghttp2Stream::OnInboundHeader(const FString& Name, const FString& Value)
{
	// Initial response HEADERS carry a ':status' pseudo-header and precede any DATA. Once DATA has been
	// received (or the initial header block has been delivered), subsequent headers are trailers.
	const bool bIsTrailer = bAnyDataReceived || bHeadersDelivered;
	if (bIsTrailer)
	{
		PendingTrailers.Add(Name, Value);
	}
	else
	{
		ResponseHeaders.Add(Name, Value);
	}
}

void FNghttp2Stream::OnBeginHeaderBlock()
{
	HeaderBlockBytes = 0;
	HeaderBlockEntries = 0;
}

bool FNghttp2Stream::AccountInboundHeader(size_t NameLen, size_t ValueLen)
{
	if (bHeaderListTooLarge)
	{
		return false;
	}
	// Each length is bounded by nghttp2's HPACK decoder (64 KiB per field), so the int64 sum cannot overflow.
	const int64 FieldSize = (int64)NameLen + (int64)ValueLen + 32;
	if (HeaderBlockEntries + 1 > GrpcMaxHeaderListEntries || (int64)HeaderBlockBytes + FieldSize > (int64)GrpcMaxHeaderListSize)
	{
		bHeaderListTooLarge = true;
		return false;
	}
	++HeaderBlockEntries;
	HeaderBlockBytes += (int32)FieldSize;
	return true;
}

void FNghttp2Stream::OnHeadersComplete()
{
	if (bHeadersDelivered)
	{
		// This END_HEADERS terminates a trailer block; nothing more to deliver here (trailers are read
		// at close time).
		return;
	}

	// A 1xx informational response (100 Continue, 103 Early Hints) is not the response: drop its headers and wait for
	// the final header block. nghttp2 categorizes the 1xx block as NGHTTP2_HCAT_RESPONSE and the final one as
	// NGHTTP2_HCAT_HEADERS, and it already rejects a 1xx with END_STREAM or after DATA (and 101 over HTTP/2); the stream
	// classifies blocks itself, so check the status here. Its header list budget resets in OnBeginHeaderBlock.
	if (!bAnyDataReceived)
	{
		const FString* InformationalStatus = ResponseHeaders.Find(TEXT(":status"));
		if (InformationalStatus != nullptr && InformationalStatus->Len() == 3 && (*InformationalStatus)[0] == TEXT('1'))
		{
			ResponseHeaders.Reset();
			return;
		}
	}
	bHeadersDelivered = true;

	// A response that is not gRPC (gRPC PROTOCOL-HTTP2: a non-200 :status, or a content-type other than
	// application/grpc[+fmt|;params]) comes from a proxy or load balancer. Its body (an error page) must not reach
	// the gRPC frame reader, and its headers are not gRPC initial metadata. The close maps the HTTP status.
	const FString* HttpStatus = ResponseHeaders.Find(TEXT(":status"));
	const FString* ContentType = ResponseHeaders.Find(TEXT("content-type"));
	if ((HttpStatus != nullptr && *HttpStatus != TEXT("200")) || (ContentType != nullptr && !IsGrpcContentType(*ContentType)))
	{
		bNonGrpcResponse = true;
		return;
	}

	// Strip pseudo-headers (names starting with ':') before handing to the call layer.
	FGrpcMetadata Initial;
	for (const TPair<FString, FString>& Pair : ResponseHeaders.Entries)
	{
		if (Pair.Key.Len() > 0 && Pair.Key[0] == TEXT(':'))
		{
			continue;
		}
		Initial.Add(Pair.Key, Pair.Value);
	}

	OnHeadersDelegate.ExecuteIfBound(Initial);
}

bool FNghttp2Stream::OnDataChunk(TArrayView<const uint8> Bytes)
{
	if (bClosed)
	{
		return false; // closed locally (cancel while connecting): nobody receives it, acknowledge at once
	}
	bAnyDataReceived = true;
	if (bNonGrpcResponse)
	{
		return false; // a proxy's error body: dropped, acknowledged at once (the peer's window keeps moving)
	}
	bConsumeDeferred = false;
	OnMessageBytesDelegate.ExecuteIfBound(Bytes);
	const bool bDeferred = bConsumeDeferred;
	bConsumeDeferred = false;
	return bDeferred;
}

bool FNghttp2Stream::IsGrpcContentType(const FString& ContentType)
{
	// "application/grpc", optionally followed by "+format" (application/grpc+proto) or ";parameters".
	static const FString Prefix = TEXT("application/grpc");
	if (!ContentType.StartsWith(Prefix, ESearchCase::IgnoreCase))
	{
		return false;
	}
	return ContentType.Len() == Prefix.Len() || ContentType[Prefix.Len()] == TEXT('+') || ContentType[Prefix.Len()] == TEXT(';');
}

namespace
{
	// gRPC http-grpc-status-mapping.md: the status for a response that carries no grpc-status, from its HTTP status.
	EGrpcStatus MapHttpStatusToGrpcStatus(int32 HttpStatus)
	{
		switch (HttpStatus)
		{
		case 400: return EGrpcStatus::Internal;
		case 401: return EGrpcStatus::Unauthenticated;
		case 403: return EGrpcStatus::PermissionDenied;
		case 404: return EGrpcStatus::Unimplemented;
		case 429:
		case 502:
		case 503:
		case 504: return EGrpcStatus::Unavailable;
		default:  return EGrpcStatus::Unknown;
		}
	}
}

void FNghttp2Stream::OnStreamClosed(uint32 Http2ErrorCode)
{
	if (bClosed)
	{
		return;
	}
	bClosed = true;

	// grpc-status / grpc-message are authoritative when present. Normally they arrive in the trailing
	// HEADERS block. But a "Trailers-Only" response — a single HEADERS block carrying :status AND
	// grpc-status with END_STREAM and no DATA, which real gRPC servers send for fast errors — delivers
	// them in the INITIAL header block, which our classifier filed into ResponseHeaders. Accept the
	// status from whichever block actually carried it so a Trailers-Only error is not lost as Unknown.
	const FGrpcMetadata* StatusSource = nullptr;
	if (PendingTrailers.Find(UE::Grpc::Header_GrpcStatus) != nullptr)
	{
		StatusSource = &PendingTrailers;
	}
	else if (ResponseHeaders.Find(UE::Grpc::Header_GrpcStatus) != nullptr)
	{
		StatusSource = &ResponseHeaders; // Trailers-Only response
	}

	EGrpcStatus Status = EGrpcStatus::Unknown;
	FGrpcMetadata Trailers;
	// The response's HTTP status (initial header block). Not 200 without a grpc-status: mapped per the gRPC spec.
	const FString* HttpStatus = ResponseHeaders.Find(TEXT(":status"));

	if (bCancelRequested)
	{
		// Our own Cancel() wins over how the connection ended the stream (for example REFUSED_STREAM when the
		// connection failed or shut down after the cancel was requested, or a header block over the limit that
		// arrived after the cancel).
		Status = EGrpcStatus::Cancelled;
	}
	else if (bHeaderListTooLarge)
	{
		// We reset the stream because a received header block went over the limit (OnHeaderCallback).
		Status = EGrpcStatus::ResourceExhausted;
		Trailers.Add(UE::Grpc::Header_GrpcMessage, FString::Printf(TEXT("received header list larger than %d bytes or %d fields"),
			(int32)GrpcMaxHeaderListSize, (int32)GrpcMaxHeaderListEntries));
	}
	else if (StatusSource != nullptr && (bRemoteEndStream || Http2ErrorCode != NGHTTP2_REFUSED_STREAM))
	{
		// A grpc-status the server ended the stream with wins over a later connection-loss close (REFUSED_STREAM).
		// CONNECT_ERROR is not special: with a grpc-status it is the status, without one it maps below (Internal).
		// Build the trailers metadata passed to the call layer (strip pseudo-headers, keep grpc-* etc.).
		for (const TPair<FString, FString>& Pair : StatusSource->Entries)
		{
			if (Pair.Key.Len() > 0 && Pair.Key[0] == TEXT(':'))
			{
				continue;
			}
			Trailers.Add(Pair.Key, Pair.Value);
		}
		const FGrpcError Error = UE::Grpc::ParseTrailers(Trailers);
		Status = Error.Status;
	}
	else if (Http2ErrorCode == NGHTTP2_REFUSED_STREAM)
	{
		// Never processed by the server, or a local connection loss / shutdown (FailAllStreams): retry-safe.
		Status = EGrpcStatus::Unavailable;
	}
	else if (bNonGrpcResponse || (HttpStatus != nullptr && *HttpStatus != TEXT("200")))
	{
		// No grpc-status: a proxy or load balancer answered (e.g. 503, or 200 with an HTML page), not the gRPC
		// server. The HTTP status maps (200 maps to Unknown).
		const FString StatusText = HttpStatus != nullptr ? *HttpStatus : FString(TEXT("(none)"));
		Status = MapHttpStatusToGrpcStatus(FCString::Atoi(*StatusText));
		const FString* ContentType = ResponseHeaders.Find(TEXT("content-type"));
		Trailers.Add(UE::Grpc::Header_GrpcMessage, FString::Printf(TEXT("HTTP status %s without grpc-status (content-type %s)"),
			*StatusText, ContentType != nullptr ? **ContentType : TEXT("(none)")));
	}
	else
	{
		// No grpc-status trailer: map the HTTP/2 stream error code (gRPC PROTOCOL-HTTP2.md "Errors", grpc-core
		// status_conversion). NO_ERROR (a clean end without grpc-status), PROTOCOL_ERROR, INTERNAL_ERROR,
		// FLOW_CONTROL_ERROR, SETTINGS_TIMEOUT, STREAM_CLOSED, FRAME_SIZE_ERROR, COMPRESSION_ERROR, CONNECT_ERROR and
		// unknown codes are Internal. REFUSED_STREAM is handled above (Unavailable).
		switch (Http2ErrorCode)
		{
		case NGHTTP2_CANCEL:              Status = EGrpcStatus::Cancelled;         break;
		case NGHTTP2_ENHANCE_YOUR_CALM:   Status = EGrpcStatus::ResourceExhausted; break;
		case NGHTTP2_INADEQUATE_SECURITY: Status = EGrpcStatus::PermissionDenied;  break;
		default:                          Status = EGrpcStatus::Internal;          break;
		}
	}

	OnClosedDelegate.ExecuteIfBound(Status, Trailers);
}

nghttp2_ssize FNghttp2Stream::DataProviderRead(
	nghttp2_session* /*Session*/, int32_t /*StreamId*/, uint8_t* Buf, size_t Length,
	uint32_t* DataFlags, nghttp2_data_source* Source, void* /*UserData*/)
{
	FNghttp2Stream* Stream = static_cast<FNghttp2Stream*>(Source->ptr);
	check(Stream != nullptr);

	// Drain queued framed bytes into buf, popping fully-consumed frames.
	size_t Written = 0;
	while (Written < Length && Stream->OutboundFrames.Num() > 0)
	{
		TArray<uint8>& Front = Stream->OutboundFrames[0];
		const int32 Available = Front.Num() - Stream->OutboundReadCursor;
		if (Available <= 0)
		{
			Stream->OutboundFrames.RemoveAt(0);
			Stream->OutboundReadCursor = 0;
			continue;
		}

		const size_t ToCopy = FMath::Min<size_t>(Length - Written, (size_t)Available);
		FMemory::Memcpy(Buf + Written, Front.GetData() + Stream->OutboundReadCursor, ToCopy);
		Written += ToCopy;
		Stream->OutboundReadCursor += (int32)ToCopy;

		if (Stream->OutboundReadCursor >= Front.Num())
		{
			Stream->OutboundFrames.RemoveAt(0);
			Stream->OutboundReadCursor = 0;
		}
	}

	if (Written > 0)
	{
		return (nghttp2_ssize)Written;
	}

	// Nothing queued: either clean half-close (EOF) or pause until more data is submitted.
	if (Stream->bWritesDone)
	{
		*DataFlags |= NGHTTP2_DATA_FLAG_EOF; // END_STREAM with no more body
		return 0;
	}

	return NGHTTP2_ERR_DEFERRED; // SendMessage/SendWritesDone will nghttp2_session_resume_data later
}

} // namespace UE::Grpc::Nghttp2
