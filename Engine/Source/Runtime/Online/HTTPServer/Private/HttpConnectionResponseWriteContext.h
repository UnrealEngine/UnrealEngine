// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "HttpConnectionContext.h"
#include "HttpServerHttpVersion.h"
#include "HttpServerResponse.h"


class FSocket;

DECLARE_LOG_CATEGORY_EXTERN(LogHttpConnectionResponseWriteContext, Log, All);

struct FHttpConnectionResponseWriteContext final : public FHttpConnectionContext
{
public:

	/**
	 * Constructor
	 *
	 * @param InSocket The underlying connection
	 */
	FHttpConnectionResponseWriteContext(FSocket* InSocket);

	/**
     * Writes to the connection
	 *
	 * @param DeltaTime The elapsed time since the last invocation
	 * @return The state of the write context
     */
	EHttpConnectionContextState WriteStream(float DeltaTime);

	/**
	 * Resets the internal state.  
	 * Should be called before every write.
	 *
	 * @param Response The response to be written
	 */
	void ResetContext(TUniquePtr<FHttpServerResponse>&&  Response);

	/**
	 * Determine if the connection should expect multiple writes as part of this response before the next 
	 * read/close by re-using an existing FHttpResultCallback.  Streams should issue the first response callback 
	 * with an empty body to write headers.
	 *
	 * @return true if there are multiple writes expected
	 */
	bool IsMultipleWriteStream() const { return Response.IsValid() && EnumHasAnyFlags(Response->Flags, EHttpServerResponseFlags::MultipleWriteStream); }

	/**
	 * Determine if the context's current state is expecting additional body writes
	 *
	 * @return true if there are more writes
	 */
	bool HasAdditionalWrites() const { return Response.IsValid() && EnumHasAllFlags(Response->Flags, EHttpServerResponseFlags::MultipleWriteStream | EHttpServerResponseFlags::HasAdditionalWrites); }

	/**
	 * Determine if the connection should be destroyed once this response finishes writing.
	 *
	 * @return true if the current response carries the `CloseAfterWrite` flag
	 */
	bool ShouldCloseAfterWrite() const { return Response.IsValid() && EnumHasAnyFlags(Response->Flags, EHttpServerResponseFlags::CloseAfterWrite); }

	/**
	 * Returns true iff the response would be framed by connection close - i.e. a streaming response
	 * on a non-HTTP/1.1 peer where `Transfer-Encoding: chunked` is forbidden by RFC 9112 §7.1. The
	 * connection must close at end-of-stream for the client to delineate end-of-message; callers
	 * (specifically `FHttpConnection::BeginWrite`) use this to override `bKeepAlive` and emit the
	 * matching `Connection: close` response header before any body bytes are written.
	 */
	static bool ResponseForcesConnectionClose(const FHttpServerResponse& InResponse);

private:

	/**
	 * The on-the-wire framing decision for the current response. Chosen in `ResetContext` from
	 * the response flags and HTTP version; persisted across `SkipHeaderWrite` continuation
	 * writes so the same stream keeps a consistent framing across every callback re-invocation.
	 */
	enum class EHttpResponseFraming : uint8
	{
		/** No framing decided yet (only valid before the first `ResetContext`). */
		None,
		/** Single-shot response framed with a `Content-Length` header. */
		ContentLength,
		/** Streaming response framed with `Transfer-Encoding: chunked` (HTTP/1.1+). */
		Chunked,
		/**
		 * Streaming response framed by connection close (RFC 9112 §6.3 case 7). Used for HTTP/1.0
		 * peers where `Transfer-Encoding: chunked` is forbidden by RFC 9112 §7.1; the response
		 * carries `Connection: close` to signal the framing intent to the client.
		 */
		CloseDelimited,
	};

	/**
	 * Writes the caller-supplied Bytes up to BytesLen as permitted by the socket
	 *
     * @param  Bytes The bytes to write
	 * @param  The desired number of bytes to write
	 * @param  OutBytesWritten The number of bytes actually written
	 * @return true if the write was successful, false otherwise
	 */
	bool WriteBytes(const uint8* Bytes, int32 BytesLen, int32 &OutBytesWritten);

	/**
	 * Writes any remaining unsent bytes of `Buffer`, advancing `InOutBytesWritten` by the amount
	 * actually written. No-ops when the buffer is already drained, so callers can invoke this
	 * unconditionally on every tick.
	 *
	 * @param  Buffer            The buffer to drain
	 * @param  InOutBytesWritten The bytes-already-written counter; advanced on success
	 * @return                   true on success (including no-op), false on a socket-send failure
	 */
	bool WriteRemainingBytes(const TArray<uint8>& Buffer, int32& InOutBytesWritten);


	/**
	 * Determines whether the header has been completely written
	 * @return true if the header has been completely written, false otherwise
	 */
	bool IsWriteHeaderComplete() const;

	/**
	 * Determines whether the body has been completely written
	 * @return true if the body has been completely written, false otherwise
	 */
	bool IsWriteBodyComplete() const;

	/**
	 * Creates a UTF8-serialized HTTP header in byte representation
	 *
	 * @param  HttpVersion  The HTTP version
	 * @param  ResponseCode The HTTP response code
	 * @param  HeadersMap   The associative header key to values map
	 * @return              The UTF8-encoded byte representation
	 */
	static TArray<uint8> SerializeHeadersUtf8(HttpVersion::EHttpServerHttpVersion HttpVersion, EHttpServerResponseCodes ResponseCode, const TMap<FString, TArray<FString>>& HeadersMap);

	/**
	 * Selects the framing for an outbound response from its flags + HTTP version. Single source of
	 * truth: `ResetContext` calls this to set up the write pipeline, and `ResponseForcesConnectionClose`
	 * is the public façade for `FHttpConnection::BeginWrite`'s `bKeepAlive` coupling. Pure function.
	 *
	 * @param  InResponse  The response whose flags and HTTP version select the framing
	 * @return             `Chunked` for HTTP/1.1+ streaming, `CloseDelimited` for streaming on lower
	 *                     versions (RFC 9112 §7.1 forbids chunked below 1.1), `ContentLength`
	 *                     otherwise
	 */
	static EHttpResponseFraming DetermineFraming(const FHttpServerResponse& InResponse);

	/**
	 * Wraps the given bytes in a `Transfer-Encoding: chunked` envelope - `<hex-size>\r\n<bytes>\r\n` -
	 * returning the wrapped form. Empty input yields empty output so opening-only streaming responses
	 * (the SSE empty first write) produce no on-the-wire chunk.
	 */
	static TArray<uint8> WrapBytesAsChunk(TArrayView<const uint8> ChunkData);

	/**
	 * Appends the chunked-transfer terminator `0\r\n\r\n` to `InResponse.Body`. Called from
	 * `WriteStream`'s final-write branch, gated on `Framing == Chunked && !HasAdditionalWrites()`,
	 * which covers both the `MultipleWriteStream` terminal write and the `StreamingBodyQueue`
	 * end-of-stream drain (queue empty after `StreamingBodyComplete=true`).
	 */
	static void AppendChunkedTerminator(FHttpServerResponse& InResponse);

	/**
	 * Appends a streaming-body chunk to `Response->Body`, wrapping it in the chunked envelope
	 * when `Framing == Chunked`. Used by the `StreamingBodyQueue` dequeue paths.
	 */
	void AppendStreamingBodyChunk(TArray<uint8>&& Chunk);

private:

	/** The underlying connection */
	FSocket* Socket;
	/** The response to write */
	TUniquePtr<FHttpServerResponse> Response;
	/** State  */
	TArray<uint8> HeaderBytes;
	/** The total number of header bytes written */
	int32 HeaderBytesWritten = 0;
	/** The total number of body bytes written */
	int32 BodyBytesWritten = 0;
	/** For streaming responses, defer sending headers until first chunk arrives */
	bool bStreamingHeadersPending = false;
	/** Framing for the current response, chosen in `ResetContext`. */
	EHttpResponseFraming Framing = EHttpResponseFraming::None;
	/** True once the chunked terminator (`0\r\n\r\n`) has been appended to `Response->Body`. */
	bool bChunkedTerminatorAppended = false;
};