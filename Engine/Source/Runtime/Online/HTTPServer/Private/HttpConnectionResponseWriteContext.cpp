// Copyright Epic Games, Inc. All Rights Reserved.

#include "HttpConnectionResponseWriteContext.h"
#include "HttpServerResponse.h"
#include "HttpServerHttpVersion.h"
#include "HttpServerConstantsPrivate.h"
#include "Containers/UnrealString.h"
#include "Math/UnrealMathUtility.h"
#include "Serialization/Archive.h"
#include "Sockets.h"
#include "SocketSubsystem.h"

DEFINE_LOG_CATEGORY(LogHttpConnectionResponseWriteContext);

FHttpConnectionResponseWriteContext::FHttpConnectionResponseWriteContext(FSocket* InSocket)
	: Socket(InSocket)
{
}

void FHttpConnectionResponseWriteContext::ResetContext(TUniquePtr<FHttpServerResponse>&& Resp, bool bHeadersOnly)
{
	Response = MoveTemp(Resp);
	ElapsedIdleTime = 0.0f;
	ErrorBuilder.Empty();

	HeaderBytesWritten = 0;
	BodyBytesWritten = 0;
	HeaderBytes.Empty();
	bStreamingHeadersPending = false;
	BodyStreamChunk.Empty();
	BodyStreamStart = 0;
	BodyStreamSize = 0;
	BodyStreamBytesRead = 0;

	if (Response)
	{
		if (Response->BodyStream.IsValid())
		{
			FArchive& Archive = *Response->BodyStream;
			if (IsReadableBodyStream(Archive))
			{
				BodyStreamStart = Archive.Tell();
				BodyStreamSize = Archive.TotalSize() - BodyStreamStart;
			}
			else
			{
				BodyStreamSize = INDEX_NONE;
			}
		}

		const bool bSkipHeaders = EnumHasAnyFlags(Response->Flags, EHttpServerResponseFlags::SkipHeaderWrite);

		if (bSkipHeaders)
		{
			// Continuation write of an existing stream: body only. `HeaderBytes` stays empty so
			// `IsWriteHeaderComplete` returns true immediately and `WriteStream` proceeds to the body.
			// `Framing` and `bChunkedTerminatorAppended` are preserved from the prior `ResetContext` -
			// a continuation inherits framing from the response that opened the stream. The chunked
			// terminator is emitted by `WriteStream` on the final write (`!HasAdditionalWrites`).
			ensureMsgf(Framing != EHttpResponseFraming::None,
				TEXT("SkipHeaderWrite continuation without a prior opener: framing inheritance contract violated"));
			if (Framing == EHttpResponseFraming::Chunked)
			{
				Response->Body = WrapBytesAsChunk(Response->Body);
			}
		}
		else
		{
			Framing = DetermineFraming(*Response);
			bChunkedTerminatorAppended = false;

			switch (Framing)
			{
			case EHttpResponseFraming::Chunked:
				// Streaming on HTTP/1.1+: emit `Transfer-Encoding: chunked`, wrap any preloaded body,
				// defer header serialization for the queue path so headers wait for the first chunk.
				Response->Headers.Add(UE_HTTP_SERVER_HEADER_KEYS_TRANSFER_ENCODING, { UE_HTTP_SERVER_HEADER_VALUES_CHUNKED });
				Response->Body = WrapBytesAsChunk(Response->Body);
				if (Response->StreamingBodyQueue.IsValid())
				{
					bStreamingHeadersPending = true;
				}
				else
				{
					HeaderBytes.Append(SerializeHeadersUtf8(Response->HttpVersion, Response->Code, Response->Headers));
				}
				break;

			case EHttpResponseFraming::CloseDelimited:
				// Streaming on a pre-HTTP/1.1 peer where chunked is forbidden by RFC 9112 §7.1.
				// `Connection: close` is added by `FHttpConnection::BeginWrite` together with
				// flipping `bKeepAlive=false`, so the framing decision and the connection lifecycle
				// stay coupled at a single call site.
				if (Response->StreamingBodyQueue.IsValid())
				{
					bStreamingHeadersPending = true;
				}
				else
				{
					HeaderBytes.Append(SerializeHeadersUtf8(Response->HttpVersion, Response->Code, Response->Headers));
				}
				break;

			case EHttpResponseFraming::ContentLength:
			default:
				{
					// Non-streaming response: include `Content-Length` and serialize headers now.
					const int64 ContentLength = Response->BodyStream.IsValid() ? BodyStreamSize : Response->Body.Num();
					TArray<FString> ContentLengthValue = { LexToString(ContentLength) };
					Response->Headers.Add(UE_HTTP_SERVER_HEADER_KEYS_CONTENT_LENGTH, MoveTemp(ContentLengthValue));
					HeaderBytes.Append(SerializeHeadersUtf8(Response->HttpVersion, Response->Code, Response->Headers));
					if (bHeadersOnly && BodyStreamSize >= 0)
					{
						Response->BodyStream.Reset();
					}
				}
				break;
			}
		}

		UE_LOGF(LogHttpConnectionResponseWriteContext, Verbose,
			"ResetContext framing=%d (HttpVersion=%ls, Flags=0x%x)",
			static_cast<int>(Framing), *HttpVersion::ToString(Response->HttpVersion),
			static_cast<uint32>(Response->Flags));
	}
}

bool FHttpConnectionResponseWriteContext::IsReadableBodyStream(FArchive& Archive)
{
	// Some saving archives do not implement Tell, so it is only called on a loading archive.
	if (!Archive.IsLoading() || Archive.IsError())
	{
		return false;
	}
	const int64 TotalSize = Archive.TotalSize();
	const int64 Position = Archive.Tell();
	return TotalSize >= 0 && Position >= 0 && Position <= TotalSize;
}

FString FHttpConnectionResponseWriteContext::DescribeBodyStream(FArchive& Archive)
{
	if (!Archive.IsLoading())
	{
		return TEXT("IsLoading=0");
	}
	return FString::Printf(TEXT("IsLoading=1 IsError=%d Tell=%lld TotalSize=%lld"), Archive.IsError() ? 1 : 0, Archive.Tell(), Archive.TotalSize());
}

bool FHttpConnectionResponseWriteContext::IsBodyStreamCombinedWithOtherBody(const FHttpServerResponse& InResponse)
{
	return InResponse.BodyStream.IsValid()
		&& (!InResponse.Body.IsEmpty() || InResponse.Flags != EHttpServerResponseFlags::None || InResponse.StreamingBodyQueue.IsValid());
}

bool FHttpConnectionResponseWriteContext::ResponseForcesConnectionClose(const FHttpServerResponse& InResponse)
{
	return DetermineFraming(InResponse) == EHttpResponseFraming::CloseDelimited;
}

FHttpConnectionResponseWriteContext::EHttpResponseFraming FHttpConnectionResponseWriteContext::DetermineFraming(const FHttpServerResponse& InResponse)
{
	// The archive's size is known up front, so it can be framed by Content-Length on any HTTP version.
	if (InResponse.BodyStream.IsValid())
	{
		return EHttpResponseFraming::ContentLength;
	}

	const bool bIsStreaming = EnumHasAnyFlags(InResponse.Flags, EHttpServerResponseFlags::MultipleWriteStream)
		|| InResponse.StreamingBodyQueue.IsValid();
	if (!bIsStreaming)
	{
		return EHttpResponseFraming::ContentLength;
	}
	// RFC 9112 §7.1 forbids `Transfer-Encoding: chunked` below HTTP/1.1. Fall back to close-delimited
	// framing (RFC 9112 §6.3 case 7) for older peers; `HTTP_VERSION_UNKNOWN` takes the conservative
	// route too.
	return InResponse.HttpVersion == HttpVersion::EHttpServerHttpVersion::HTTP_VERSION_1_1
		? EHttpResponseFraming::Chunked
		: EHttpResponseFraming::CloseDelimited;
}

EHttpConnectionContextState FHttpConnectionResponseWriteContext::WriteStream(float DeltaTime)
{
	ElapsedIdleTime += DeltaTime;

	if (Response->BodyStream.IsValid())
	{
		return WriteBodyStream();
	}

	// -----------------------------------------------------------------------
	// Streaming body: defer headers until first chunk, then send deferred headers
	// -----------------------------------------------------------------------
	if (bStreamingHeadersPending && Response->StreamingBodyQueue.IsValid())
	{
		TArray<uint8> Chunk;
		if (Response->StreamingBodyQueue->Dequeue(Chunk))
		{
			// First chunk arrived - serialize headers now and start the body with the wrapped chunk.
			HeaderBytes.Append(SerializeHeadersUtf8(Response->HttpVersion, Response->Code, Response->Headers));
			bStreamingHeadersPending = false;
			AppendStreamingBodyChunk(MoveTemp(Chunk));
		}
		else if (Response->StreamingBodyComplete.IsValid() && Response->StreamingBodyComplete->Load(EMemoryOrder::Relaxed))
		{
			// Producer signaled completion without ever enqueuing a chunk: serialize headers now so
			// `WriteStream` can flush an empty body (chunked terminator only). Without this branch
			// `IsWriteHeaderComplete` would stay false forever and the connection would idle out.
			HeaderBytes.Append(SerializeHeadersUtf8(Response->HttpVersion, Response->Code, Response->Headers));
			bStreamingHeadersPending = false;
			UE_LOGF(LogHttpConnectionResponseWriteContext, Verbose, "Streaming queue complete with empty queue: flushing headers + terminator only");
		}
	}
	else if (IsWriteHeaderComplete() && Response->StreamingBodyQueue.IsValid())
	{
		TArray<uint8> Chunk;
		while (Response->StreamingBodyQueue->Dequeue(Chunk))
		{
			AppendStreamingBodyChunk(MoveTemp(Chunk));
		}
	}

	// -----------------------------------------------------------------------
	// Drain headers, then body, off the same socket-write pipeline.
	// -----------------------------------------------------------------------
	if (!WriteRemainingBytes(HeaderBytes, HeaderBytesWritten))
	{
		AddError(UE_HTTP_SERVER_ERROR_STR_SOCKET_SEND_FAILURE);
		return EHttpConnectionContextState::Error;
	}

	// While waiting for the next chunk the queue will be empty and `WriteRemainingBytes` won't fire,
	// causing `ElapsedIdleTime` to accumulate and prematurely trigger the write-idle timeout. This
	// is not truly idle - we are mid-stream waiting for the producer - so keep the timer from
	// expiring as long as streaming is still in progress.
	if (!bStreamingHeadersPending && IsWriteHeaderComplete() && Response->StreamingBodyQueue.IsValid())
	{
		if (!Response->StreamingBodyComplete.IsValid() || !Response->StreamingBodyComplete->Load(EMemoryOrder::Relaxed))
		{
			ElapsedIdleTime = 0.0f;
		}
	}

	if (IsWriteHeaderComplete() && !WriteRemainingBytes(Response->Body, BodyBytesWritten))
	{
		AddError(UE_HTTP_SERVER_ERROR_STR_SOCKET_SEND_FAILURE);
		return EHttpConnectionContextState::Error;
	}

	if (IsWriteHeaderComplete() && IsWriteBodyComplete())
	{
		// If streaming is in progress, stay in Continue until all chunks are enqueued and written.
		if (Response->StreamingBodyQueue.IsValid() &&
			(!Response->StreamingBodyComplete.IsValid() || !Response->StreamingBodyComplete->Load(EMemoryOrder::Relaxed)))
		{
			return EHttpConnectionContextState::Continue;
		}
		// Complete flag is set: final drain to catch any chunks enqueued just before the flag store.
		if (Response->StreamingBodyQueue.IsValid())
		{
			TArray<uint8> Chunk;
			while (Response->StreamingBodyQueue->Dequeue(Chunk))
			{
				AppendStreamingBodyChunk(MoveTemp(Chunk));
			}
			if (!IsWriteBodyComplete())
			{
				return EHttpConnectionContextState::Continue;
			}
		}
		// Final write of a chunked stream: emit the terminator (`0\r\n\r\n`) once and flush it below.
		// `HasAdditionalWrites` is true on the opening / intermediate
		// responses of a stream (`MultipleWriteStream | HasAdditionalWrites`), so the terminator
		// only fires when the caller signals "this is the last response" by clearing that flag.
		// `StreamingBodyQueue` responses that set the flag stay open across queue drains until a
		// subsequent callback response clears it - matching the engine's two-deep callback contract.
		if (Framing == EHttpResponseFraming::Chunked && !HasAdditionalWrites() && !bChunkedTerminatorAppended)
		{
			AppendChunkedTerminator(*Response);
			bChunkedTerminatorAppended = true;
			UE_LOGF(LogHttpConnectionResponseWriteContext, Verbose, "Chunked terminator appended (final write)");
			// Flush the terminator on this same tick so a caller that drives one `WriteStream` per
			// completion signal (queue drained + `StreamingBodyComplete=true`) observes `Done`
			// immediately. Only stay in `Continue` if the socket back-pressures the terminator.
			if (!WriteRemainingBytes(Response->Body, BodyBytesWritten))
			{
				AddError(UE_HTTP_SERVER_ERROR_STR_SOCKET_SEND_FAILURE);
				return EHttpConnectionContextState::Error;
			}
			if (!IsWriteBodyComplete())
			{
				return EHttpConnectionContextState::Continue;
			}
		}
		ensure(BodyBytesWritten+HeaderBytesWritten == HeaderBytes.Num()+Response->Body.Num());
		return EHttpConnectionContextState::Done;
	}

	return EHttpConnectionContextState::Continue;
}

EHttpConnectionContextState FHttpConnectionResponseWriteContext::WriteBodyStream()
{
	if (BodyStreamSize < 0)
	{
		AddError(UE_HTTP_SERVER_ERROR_STR_INVALID_BODY_STREAM);
		return EHttpConnectionContextState::Error;
	}

	if (!WriteRemainingBytes(HeaderBytes, HeaderBytesWritten))
	{
		AddError(UE_HTTP_SERVER_ERROR_STR_SOCKET_SEND_FAILURE);
		return EHttpConnectionContextState::Error;
	}
	if (!IsWriteHeaderComplete())
	{
		return EHttpConnectionContextState::Continue;
	}

	// Large enough to amortize the per-read cost of file archives, small enough that a connection holds
	// no more than this much of the body in memory.
	constexpr int64 MaxChunkSize = 64 * 1024;
	// The archive is read on the thread that ticks the server, so a fast client must not keep that
	// thread reading for the whole body in one tick.
	constexpr int32 MaxChunksPerWrite = 16;

	FArchive& Archive = *Response->BodyStream;
	for (int32 ChunksRead = 0; ; ++ChunksRead)
	{
		if (!WriteRemainingBytes(BodyStreamChunk, BodyBytesWritten))
		{
			AddError(UE_HTTP_SERVER_ERROR_STR_SOCKET_SEND_FAILURE);
			return EHttpConnectionContextState::Error;
		}
		if (BodyBytesWritten < BodyStreamChunk.Num())
		{
			return EHttpConnectionContextState::Continue;
		}

		const int64 RemainingBytes = BodyStreamSize - BodyStreamBytesRead;
		if (RemainingBytes <= 0)
		{
			break;
		}
		if (ChunksRead >= MaxChunksPerWrite)
		{
			return EHttpConnectionContextState::Continue;
		}

		// A cursor that is not where the last read left it means something else read or seeked the
		// archive. Checked before the read too, because some archives assert on a read past their end.
		const int64 ExpectedPosition = BodyStreamStart + BodyStreamBytesRead;
		const int32 ChunkSize = static_cast<int32>(FMath::Min(RemainingBytes, MaxChunkSize));
		bool bReadFailed = Archive.Tell() != ExpectedPosition;
		if (!bReadFailed)
		{
			BodyStreamChunk.SetNumUninitialized(ChunkSize, EAllowShrinking::No);
			Archive.Serialize(BodyStreamChunk.GetData(), ChunkSize);
			bReadFailed = Archive.IsError() || Archive.Tell() != ExpectedPosition + ChunkSize;
		}
		if (bReadFailed)
		{
			// The Content-Length is already on the wire, so the only way to tell the client the body is
			// incomplete is to close the connection before sending all of it.
			UE_LOGF(LogHttpConnectionResponseWriteContext, Warning, "Body stream read failed or the archive was moved by another reader after %lld/%lld bytes", BodyStreamBytesRead, BodyStreamSize);
			AddError(UE_HTTP_SERVER_ERROR_STR_BODY_STREAM_READ_FAILURE);
			return EHttpConnectionContextState::Error;
		}
		BodyStreamBytesRead += ChunkSize;
		BodyBytesWritten = 0;
	}

	// Release the archive now rather than at the next response, so a file it reads from is closed.
	Response->BodyStream.Reset();
	BodyStreamChunk.Empty();
	return EHttpConnectionContextState::Done;
}

bool FHttpConnectionResponseWriteContext::WriteRemainingBytes(const TArray<uint8>& Buffer, int32& InOutBytesWritten)
{
	if (InOutBytesWritten >= Buffer.Num())
	{
		return true;
	}
	const uint8* DataOffset = Buffer.GetData() + InOutBytesWritten;
	const int32 DataLen = Buffer.Num() - InOutBytesWritten;
	int32 BytesWritten = 0;
	if (!WriteBytes(DataOffset, DataLen, BytesWritten))
	{
		return false;
	}
	InOutBytesWritten += BytesWritten;
	return true;
}

bool FHttpConnectionResponseWriteContext::WriteBytes(const uint8* Bytes, int32 BytesLen, int32 &OutBytesWritten)
{
	OutBytesWritten = 0;
	bool bWriteSuccess = Socket->Send(Bytes, BytesLen, OutBytesWritten);
	if (!bWriteSuccess)
	{
		ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
		const ESocketErrors Err = SocketSubsystem->GetLastErrorCode();
		if (Err == SE_EWOULDBLOCK || Err == SE_TRY_AGAIN)
		{
			bWriteSuccess = true;
			OutBytesWritten = 0;
		}
		else
		{
			UE_LOGF(LogHttpConnectionResponseWriteContext, Warning, "WriteBytes sent %d/%d bytes", OutBytesWritten, BytesLen);
		}
	}

	if (OutBytesWritten > 0)
	{
		UE_LOGF(LogHttpConnectionResponseWriteContext, Verbose,
			"ElapsedIdleTime\t %f", ElapsedIdleTime);
		ElapsedIdleTime = 0.0f;
	}

	return bWriteSuccess;
}

bool FHttpConnectionResponseWriteContext::IsWriteHeaderComplete() const
{
	if (bStreamingHeadersPending)
	{
		return false;
	}
	return HeaderBytesWritten >= HeaderBytes.Num();
}

bool FHttpConnectionResponseWriteContext::IsWriteBodyComplete() const
{
	check(Response);
	return BodyBytesWritten >= Response->Body.Num();
}

TArray<uint8> FHttpConnectionResponseWriteContext::SerializeHeadersUtf8(HttpVersion::EHttpServerHttpVersion HttpVersion, EHttpServerResponseCodes ResponseCode, const TMap<FString, TArray<FString>>& HeadersMap)
{
	FString ResponseHeaderStr = FString::Printf(TEXT("%s %d\r\n"),  *HttpVersion::ToString(HttpVersion), static_cast<int16>(ResponseCode));

	for (const auto& KeyValuePair : HeadersMap)
	{
		const FString& HeaderKey = KeyValuePair.Key;
		const TArray<FString>& HeaderValues = KeyValuePair.Value;
		for (const auto& HeaderValue : HeaderValues)
		{
			const FString HeaderItem = FString::Printf(TEXT("%s: %s\r\n"), *HeaderKey, *HeaderValue);
			ResponseHeaderStr.Append(HeaderItem);
		}
	}
	ResponseHeaderStr.Append(TEXT("\r\n"));

	TArray<uint8> HeaderRawBytes;
	FTCHARToUTF8 HeaderUtf8(*ResponseHeaderStr);
	const uint8* HeaderUtf8Bytes = reinterpret_cast<const uint8*>(HeaderUtf8.Get());
	HeaderRawBytes.Append(HeaderUtf8Bytes, HeaderUtf8.Length());
	return HeaderRawBytes;
}

TArray<uint8> FHttpConnectionResponseWriteContext::WrapBytesAsChunk(TArrayView<const uint8> ChunkData)
{
	if (ChunkData.IsEmpty())
	{
		return {};
	}

	const FString ChunkHeaderStr = FString::Printf(TEXT("%X\r\n"), ChunkData.Num());
	FTCHARToUTF8 ChunkHeaderUtf8(*ChunkHeaderStr);

	TArray<uint8> Wrapped;
	Wrapped.Reserve(ChunkHeaderUtf8.Length() + ChunkData.Num() + 2);
	Wrapped.Append(reinterpret_cast<const uint8*>(ChunkHeaderUtf8.Get()), ChunkHeaderUtf8.Length());
	Wrapped.Append(ChunkData.GetData(), ChunkData.Num());
	Wrapped.Add(static_cast<uint8>('\r'));
	Wrapped.Add(static_cast<uint8>('\n'));
	return Wrapped;
}

void FHttpConnectionResponseWriteContext::AppendChunkedTerminator(FHttpServerResponse& InResponse)
{
	// RFC 9112 §7.1: a chunked body ends with a zero-length chunk followed by an (empty) trailer
	// section and a final CRLF. With no trailers this is the literal 5-byte sequence `0\r\n\r\n`.
	static constexpr uint8 Terminator[] = { '0', '\r', '\n', '\r', '\n' };
	InResponse.Body.Append(Terminator, UE_ARRAY_COUNT(Terminator));
}

void FHttpConnectionResponseWriteContext::AppendStreamingBodyChunk(TArray<uint8>&& Chunk)
{
	ensureMsgf(Framing != EHttpResponseFraming::None,
		TEXT("AppendStreamingBodyChunk called before ResetContext set the framing"));
	if (Framing == EHttpResponseFraming::Chunked)
	{
		// `WrapBytesAsChunk` takes a `TArrayView` so the chunk bytes are copied into the envelope;
		// the `&&` parameter is consumed here rather than moved through (the wrap step always copies).
		Response->Body.Append(WrapBytesAsChunk(Chunk));
	}
	else
	{
		// `ContentLength` / `CloseDelimited`: body bytes go on the wire raw.
		Response->Body.Append(MoveTemp(Chunk));
	}
}
