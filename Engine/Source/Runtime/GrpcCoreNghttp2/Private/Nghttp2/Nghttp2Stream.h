// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "GrpcCore/IGrpcTransport.h"
#include "GrpcCore/GrpcMetadata.h"
#include "GrpcCore/GrpcStatus.h"
#include "Nghttp2/Nghttp2Common.h"
#include "Templates/SharedPointer.h"

namespace UE::Grpc::Nghttp2
{

class FNghttp2Connection;

// ---------------------------------------------------------------------------------------------------
// FNghttp2Stream — one RPC == one HTTP/2 stream over the shared connection. Implements IGrpcClientStream.
//
// OWNERSHIP / LIFETIME: the owning FNghttp2Connection holds a TSharedRef in its StreamMap (the single
// owner of live streams). The call layer also holds a TSharedPtr (via StartCall's return). The nghttp2
// data provider holds a RAW FNghttp2Stream* in source.ptr; that pointer stays valid because the
// StreamMap entry is dropped in on_stream_close or in FailAllStreams (which resets the map directly);
// the session is not pumped for that stream afterwards.
//
// All methods run on the connection's owning thread (game thread, or the transport thread in
// TransportThread mode, where FNghttp2StreamProxy forwards commands and events); no locking required.
// Once the connection has dropped it, the last reference may be released on another thread (the
// proxy's); the destructor touches no shared state.
// ---------------------------------------------------------------------------------------------------
class FNghttp2Stream : public IGrpcClientStream
{
public:
	explicit FNghttp2Stream(const FGrpcMetadata& InRequestHeaders);
	virtual ~FNghttp2Stream() override;

	// --- IGrpcClientStream ---
	virtual FOnHeaders& OnHeaders() override { return OnHeadersDelegate; }
	virtual FOnMessageBytes& OnMessageBytes() override { return OnMessageBytesDelegate; }
	virtual FOnClosed& OnClosed() override { return OnClosedDelegate; }
	virtual bool SendMessage(TArrayView<const uint8> FramedBytes) override;
	virtual bool SendMessage(TArray<uint8>&& FramedBytes) override; // queues the buffer without a copy
	virtual void SendWritesDone() override;
	virtual void Cancel() override;
	virtual bool IsOpen() const override { return !bClosed; }

	// --- connection-internal wiring (called by FNghttp2Connection) ---

	// Sets the owner + the stream id assigned by nghttp2_submit_request2.
	void Bind(const TSharedRef<FNghttp2Connection, ESPMode::ThreadSafe>& InOwner, int32 InStreamId);
	int32 GetStreamId() const { return StreamId; }
	const FGrpcMetadata& GetRequestHeaders() const { return RequestHeaders; }

	// --- inbound routing from nghttp2 callbacks (called by FNghttp2Connection) ---

	// A single inbound header name/value (already lowercased by HTTP/2). Distinguishes initial response
	// headers from trailers: initial HEADERS carry a ':status' pseudo-header and arrive before any DATA;
	// anything after the first DATA (or a second HEADERS block) is a trailer.
	void OnInboundHeader(const FString& Name, const FString& Value);

	// Received header list limit (GrpcMaxHeaderListSize / GrpcMaxHeaderListEntries, per header block). The
	// connection starts a block at each HEADERS frame and accounts every field before it is copied; false once the
	// block is over the limit (the connection then resets the stream and the close reports RESOURCE_EXHAUSTED).
	void OnBeginHeaderBlock();
	bool AccountInboundHeader(size_t NameLen, size_t ValueLen);

	// END_HEADERS for a HEADERS block. Fires OnHeaders(ResponseHeaders) exactly once for the initial
	// response headers (pseudo-headers stripped). Trailer blocks do not re-fire OnHeaders. A non-gRPC response
	// (:status other than 200, or a content-type present and not application/grpc*) fires nothing: its DATA is
	// dropped (still acknowledged) and the close maps the HTTP status. A missing content-type is accepted (the
	// legacy grpc-core client does not check it either). The body is drained until the peer ends the stream; the
	// call's deadline bounds a peer that never does.
	void OnHeadersComplete();

	// A HEADERS frame with END_STREAM was received (trailers, or a Trailers-Only / non-gRPC answer): the server ended
	// the response. Its grpc-status then wins over a later connection-loss close (see OnStreamClosed).
	void OnRemoteEndStream() { bRemoteEndStream = true; }

	// "application/grpc", "application/grpc+fmt" or "application/grpc;params" (case-insensitive).
	static bool IsGrpcContentType(const FString& ContentType);

	// A chunk of raw HTTP/2 DATA. Delivered verbatim to OnMessageBytes (no de-framing: the call layer
	// owns gRPC framing). Returns true when the receiver called DeferConsume() during the delivery: it then
	// acknowledges the chunk itself (FNghttp2Connection::ConsumeReceivedBytes) once it delivered it. False: the
	// connection acknowledges it at once.
	bool OnDataChunk(TArrayView<const uint8> Bytes);

	// Called by an OnMessageBytes handler that hands the chunk to another thread: the chunk keeps counting
	// against the HTTP/2 receive windows until that thread delivered it (see OnDataChunk).
	void DeferConsume() { bConsumeDeferred = true; }
	TWeakPtr<FNghttp2Connection, ESPMode::ThreadSafe> GetOwnerConnection() const { return OwnerConnection; }

	// Stream closed by nghttp2 with the given error code. Computes EGrpcStatus and fires OnClosed exactly once.
	// Precedence: our Cancel() (Cancelled), header list over the limit (ResourceExhausted), a grpc-status the server
	// ended the stream with (HEADERS with END_STREAM), REFUSED_STREAM (Unavailable: never processed, also every local
	// connection loss), any other grpc-status, a non-gRPC response (non-200 :status or non-gRPC content-type:
	// gRPC http-grpc-status-mapping, 200 -> Unknown), then the HTTP/2 error code (gRPC PROTOCOL-HTTP2.md: CANCEL ->
	// Cancelled, ENHANCE_YOUR_CALM -> ResourceExhausted, INADEQUATE_SECURITY -> PermissionDenied, any other -> Internal).
	void OnStreamClosed(uint32 Http2ErrorCode);

	// The nghttp2 data-provider read callback (the heart of outbound DATA). source.ptr is the raw
	// FNghttp2Stream*. Copies up to 'length' bytes of queued framed data into buf; emits
	// NGHTTP2_DATA_FLAG_EOF on clean half-close; returns NGHTTP2_ERR_DEFERRED to pause when no data is
	// queued and writes are not yet done.
	static nghttp2_ssize DataProviderRead(
		nghttp2_session* Session, int32_t StreamId, uint8_t* Buf, size_t Length,
		uint32_t* DataFlags, nghttp2_data_source* Source, void* UserData);

private:
	// Single-cast delegates owned by this stream and returned by the accessors.
	FOnHeaders OnHeadersDelegate;
	FOnMessageBytes OnMessageBytesDelegate;
	FOnClosed OnClosedDelegate;

	TWeakPtr<FNghttp2Connection, ESPMode::ThreadSafe> OwnerConnection;
	int32 StreamId = -1;

	FGrpcMetadata RequestHeaders;  // captured at construction (StartStream)
	FGrpcMetadata ResponseHeaders; // accumulated initial headers
	FGrpcMetadata PendingTrailers; // accumulated trailing headers

	// Outbound DATA: a queue of already-framed (EncodeFrame'd) messages and a cursor into the front one.
	TArray<TArray<uint8>> OutboundFrames;
	int32 OutboundReadCursor = 0;

	bool bWritesDone = false;       // client half-close requested (data provider may emit EOF)
	bool bHeadersDelivered = false; // OnHeaders fired guard
	bool bAnyDataReceived = false;  // distinguishes initial-vs-trailers
	bool bClosed = false;           // OnClosed fired / stream dead
	bool bCancelRequested = false;  // Cancel() issued an RST_STREAM
	bool bConsumeDeferred = false;  // set by DeferConsume during the current OnDataChunk
	bool bHeaderListTooLarge = false; // a received header block went over the limit: close RESOURCE_EXHAUSTED
	bool bNonGrpcResponse = false;  // initial headers were not gRPC (OnHeadersComplete): drop DATA, map the HTTP status
	bool bRemoteEndStream = false;  // a HEADERS frame with END_STREAM was received (OnRemoteEndStream)
	int32 HeaderBlockBytes = 0;     // current header block, RFC 9113 accounting (name + value + 32)
	int32 HeaderBlockEntries = 0;   // current header block, number of fields
};

} // namespace UE::Grpc::Nghttp2
