// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

namespace UE::IoStore::HTTP
{

////////////////////////////////////////////////////////////////////////////////
class FRequestCloak
	: public FBuffer
{
public:
	using FBuffer::FBuffer;

	void			Begin(FAnsiStringView Method, FAnsiStringView Path);
	void			AddHeader(FAnsiStringView Key, FAnsiStringView Value);
	void			End();
	FOutcome		TrySendRequest(FHttpPeer& Peer);

protected:
	bool			IsHeadMethod() const;

private:
	FRequestCloak&	operator << (FAnsiStringView Value);
	uint16			HeaderLeft;
	uint16			AlreadySent = 0;
	int16			HeaderRight = -1;
	int8			MethodLength = -1;
	bool			IsHead;
};

////////////////////////////////////////////////////////////////////////////////
bool FRequestCloak::IsHeadMethod() const
{
	return IsHead;
}

////////////////////////////////////////////////////////////////////////////////
void FRequestCloak::Begin(FAnsiStringView Method, FAnsiStringView Path)
{
	check(MethodLength < 0);
	AlreadySent = uint16(GetSize());
	*this << Method << " " << Path << " HTTP/1.1" "\r\n";
	MethodLength = int8(Method.Len());
	HeaderLeft = uint16(GetSize());
	IsHead = Method.Equals("HEAD", ESearchCase::IgnoreCase);
}

////////////////////////////////////////////////////////////////////////////////
void FRequestCloak::AddHeader(FAnsiStringView Key, FAnsiStringView Value)
{
	check(HeaderRight < 0);
	*this << Key << ":" << Value << "\r\n";
}

////////////////////////////////////////////////////////////////////////////////
void FRequestCloak::End()
{
	*this << "\r\n";
	HeaderRight = int16(GetSize());
}

////////////////////////////////////////////////////////////////////////////////
FRequestCloak& FRequestCloak::operator << (FAnsiStringView Value)
{
	uint32 Length = uint32(Value.Len());
	FBuffer::FMutableSection Section = GetMutableFree(Length);
	::memcpy(Section.Data, Value.GetData(), Length);
	AdvanceUsed(Length);
	return *this;
}

////////////////////////////////////////////////////////////////////////////////
FOutcome FRequestCloak::TrySendRequest(FHttpPeer& Peer)
{
	const char* SendData = GetData();
	int32 SendSize = GetSize();

	SendData += AlreadySent;
	SendSize -= AlreadySent;
	check(SendSize > 0);

	FOutcome Outcome = Peer.Send(SendData, SendSize);
	if (!Outcome.IsOk())
	{
		return Outcome;
	}

	int32 Result = Outcome.GetResult();
	AlreadySent += uint16(Result);
	if (AlreadySent == GetSize())
	{
		return FOutcome::Ok();
	}

	check(AlreadySent < GetSize());
	return FOutcome::Waiting();
}



////////////////////////////////////////////////////////////////////////////////
class FResponseCloak
	: public FRequestCloak
{
public:
	using FRequestCloak::FRequestCloak;

	FOutcome		TryRecvResponse(FHttpPeer& Peer);
	bool			IsKeepAlive() const;
	uint32			GetStatusCode() const;
	FAnsiStringView	GetStatusMessage() const;
	int64			GetContentLength() const;
	bool			IsChunked() const;
	bool			HasBody() const;
	void			ReadHeaders(FResponse::FHeaderSink Sink) const;

protected:
	const char*		GetMessageRight() const;

private:
	FOutcome		Parse();
	int64			ContentLength = -1;
	FMessageOffsets	Offsets = {};
	int16			MessageLeft = -1;
	int16			MessageRight = -1;
	uint16			StatusCode = 0;
	uint8			bKeepAlive : 1;
	uint8			bChunked : 1;
	uint8			bHasBody : 1;
	uint8			_Unused : 6;
};

////////////////////////////////////////////////////////////////////////////////
bool FResponseCloak::IsKeepAlive() const
{
	return (MessageRight > 0) ? bKeepAlive : true;
}

////////////////////////////////////////////////////////////////////////////////
uint32 FResponseCloak::GetStatusCode() const
{
	check(StatusCode >= 100);
	return StatusCode;
}

////////////////////////////////////////////////////////////////////////////////
FAnsiStringView	FResponseCloak::GetStatusMessage() const
{
	check(Offsets.Message > 0);
	const char* Cursor = GetData() + MessageLeft;
	return FAnsiStringView(Cursor + Offsets.Message, Offsets.Headers - Offsets.Message);
}

////////////////////////////////////////////////////////////////////////////////
int64 FResponseCloak::GetContentLength() const
{
	check(Offsets.Headers > 0);
	return ContentLength;
}

////////////////////////////////////////////////////////////////////////////////
bool FResponseCloak::IsChunked() const
{
	check(MessageRight > 0);
	return bChunked;
}

////////////////////////////////////////////////////////////////////////////////
bool FResponseCloak::HasBody() const
{
	return bHasBody;
}

////////////////////////////////////////////////////////////////////////////////
void FResponseCloak::ReadHeaders(FResponse::FHeaderSink Sink) const
{
	uint32 Offset = MessageLeft + Offsets.Headers;
	uint32 Length = MessageRight - Offset - 2; // "-2" trims off '\r\n' that signals end of headers
	const char* Cursor = GetData() + Offset;
	FAnsiStringView Headers(Cursor, Length);
	UE::IoStore::HTTP::EnumerateHeaders(Headers, Sink);
}

////////////////////////////////////////////////////////////////////////////////
const char* FResponseCloak::GetMessageRight() const
{
	return GetData() + MessageRight;
}

////////////////////////////////////////////////////////////////////////////////
FOutcome FResponseCloak::TryRecvResponse(FHttpPeer& Peer)
{
	auto FindMessageTerminal = [] (const char* Cursor, int32 Length)
	{
		for (int32 i = 4; i <= Length; ++i)
		{
			uint32 Candidate;
			::memcpy(&Candidate, Cursor + i - 4, sizeof(Candidate));
			if (Candidate == 0x0a0d0a0d)
			{
				return i;
			}

			i += (Cursor[i - 1] > 0x0d) ? 3 : 0;
		}

		return -1;
	};

	if (MessageLeft < 0)
	{
		MessageLeft = int16(GetSize());
		bKeepAlive = true;
		bChunked = false;
	}

	while (true)
	{
		static const uint32 PageSize = 256;
		static const uint32 MaxHeaderSize = 8 << 10;

		auto [Dest, DestSize] = GetMutableFree(0, PageSize);
		FOutcome Outcome = Peer.Recv(Dest, DestSize);
		if (!Outcome.IsOk())
		{
			return Outcome;
		}

		int32 Result = Outcome.GetResult();
		AdvanceUsed(Result);

		// Rewind a little to cover cases where the terminal is fragmented across
		// recv() calls
		uint32 DestBias = 0;
		if (Dest - 3 >= GetData() + MessageLeft)
		{
			Dest -= (DestBias = 3);
		}

		int32 MessageEnd = FindMessageTerminal(Dest, Result + DestBias);
		if (MessageEnd < 0)
		{
			if (GetSize() - MessageLeft > MaxHeaderSize)
			{
				return FOutcome::Error("Headers have grown larger than expected");
			}

			continue;
		}

		MessageRight = int16(ptrdiff_t(Dest + MessageEnd - GetData()));
		return Parse();
	}
}

////////////////////////////////////////////////////////////////////////////////
FOutcome FResponseCloak::Parse()
{
	const char* Cursor = GetData() + MessageLeft;
	FAnsiStringView MessageView(Cursor, MessageRight - MessageLeft);

	if (ParseMessage(MessageView, Offsets) < 0)
	{
		return FOutcome::Error("Failed to parse message status");
	}

	FAnsiStringView StatusCodeView(
		Cursor + Offsets.StatusCode,
		Offsets.Message - Offsets.StatusCode
	);
	StatusCode = uint16(CrudeToInt(StatusCodeView));
	if (uint32(StatusCode - 100) > 899)
	{
		return FOutcome::Error("Invalid status code", StatusCode);
	}

	static const uint32 Flag_Length		= 1 << 0;
	static const uint32 Flag_XferEnc	= 1 << 1;
	static const uint32 Flag_Connection = 1 << 2;
	static const uint32 Flag_All		= 0x07;
	uint32 Flags = 0;

	ReadHeaders(
		[this, &Flags] (FAnsiStringView Name, FAnsiStringView Value) mutable
		{
			// todo; may need smarter value handling; ;/, separated options & key-value pairs (ex. in rfc2068)

			if (Name.Equals("Content-Length", ESearchCase::IgnoreCase))
			{
				ContentLength = int32(CrudeToInt(Value));
				Flags |= Flag_Length;
			}

			else if (Name.Equals("Transfer-Encoding", ESearchCase::IgnoreCase))
			{
				bChunked = Value.Equals("chunked", ESearchCase::IgnoreCase);
				Flags |= Flag_XferEnc;
			}

			else if (Name.Equals("Connection", ESearchCase::IgnoreCase))
			{
				bKeepAlive = !Value.Equals("close");
				Flags |= Flag_Connection;
			}

			return Flags != Flag_All;
		}
	);

	bHasBody = (StatusCode != 304);
	bHasBody &= !IsHeadMethod();
	bHasBody &= bChunked | (ContentLength > 0);

	if (Flags & Flag_Length)
	{
		if ((StatusCode <= 100) | (StatusCode == 204) | (Flags & Flag_XferEnc))
		{
			return FOutcome::Error("Unexpected Content-Length field", StatusCode);
		}

		if (ContentLength < 0)
		{
			return FOutcome::Error("Invalid Content-Length field", uint32(ContentLength));
		}

		if ((GetSize() - MessageRight) > ContentLength)
		{
			return FOutcome::Error("More data received that expected");
		}
	}
	else if (Flags & Flag_XferEnc)
	{
		if (!bChunked)
		{
			return FOutcome::Error("Unsupported Transfer-Encoding");
		}
		ContentLength = -1;
	}
	else if (bHasBody)
	{
		return FOutcome::Error("Missing Content-Length field");
	}
	else if (GetSize() > uint32(MessageRight))
	{
		return FOutcome::Error("Received content when none was expected");
	}

	return FOutcome::Ok();
}



////////////////////////////////////////////////////////////////////////////////
class FBodyCloak
	: public FResponseCloak
{
public:
	using FResponseCloak::FResponseCloak;

	int64				GetRemaining() const;
	FOutcome			TryRecv(FMutableMemoryView Dest, FHttpPeer& Peer);

private:
	enum class EState : uint8 { Init, Recv, Prologue, Chunk, Epilogue, Done };

	FOutcome			Gather(FMutableMemoryView Dest, FHttpPeer& Peer);
	FOutcome			Init(FMutableMemoryView Dest, FHttpPeer& Peer);
	FOutcome			Recv(FMutableMemoryView Dest, FHttpPeer& Peer);
	FOutcome			Prologue(FMutableMemoryView Dest, FHttpPeer& Peer);
	FOutcome			Chunk(FMutableMemoryView Dest, FHttpPeer& Peer);
	FOutcome			Epilogue(FMutableMemoryView Dest, FHttpPeer& Peer);
	FMemoryView			Overspill;
	FMutableMemoryView	Scratch;
	int64				Remaining = 0;
	EState				State = EState::Init;

	enum
	{
		HeaderBufSize	= 32,
		CrLfLength		= 2,
		EndOfXfer		= -1,
	};
};

////////////////////////////////////////////////////////////////////////////////
int64 FBodyCloak::GetRemaining() const
{
	return (State == EState::Recv) ? Remaining : -1;
}

////////////////////////////////////////////////////////////////////////////////
FOutcome FBodyCloak::TryRecv(FMutableMemoryView Dest, FHttpPeer& Peer)
{
	FOutcome Outcome = FOutcome::None();

	switch (State)
	{
	case EState::Init:	Outcome = Init(Dest, Peer);		break;
	case EState::Recv:	Outcome = Recv(Dest, Peer);		break;
	default:			Outcome = Gather(Dest, Peer);	break;
	case EState::Done:	Outcome = FOutcome::Error("Transaction is complete"); break;
	}

	if (Outcome.IsOk())
	{
		State = EState::Done;
	}

	return Outcome;
}

////////////////////////////////////////////////////////////////////////////////
FOutcome FBodyCloak::Gather(FMutableMemoryView Dest, FHttpPeer& Peer)
{
	FOutcome Outcome = FOutcome::None();

	bool bDone = false;
	int32 Size = 0;
	do
	{
		switch (State)
		{
		case EState::Prologue:	Outcome = Prologue(Dest, Peer); break;
		case EState::Chunk:		Outcome = Chunk(Dest, Peer);	break;
		case EState::Epilogue:	Outcome = Epilogue(Dest, Peer);	break;
		default:				Outcome = FOutcome::Error("Unexpected try-chunked state"); break;
		}

		if (Outcome.IsError())
		{
			return Outcome;
		}

		bDone = Outcome.IsOk();
		int32 Result = Outcome.GetResult();
		if (Result == 0)
		{
			break;
		}

		Size += Result;
		Dest = Dest.Mid(Result);
	}
	while (!Dest.IsEmpty());

	return bDone ? FOutcome::Ok(Size) : FOutcome::Waiting(Size);
}

////////////////////////////////////////////////////////////////////////////////
FOutcome FBodyCloak::Init(FMutableMemoryView Dest, FHttpPeer& Peer)
{
	const char* DataEnd = GetData() + GetSize();
	const char* MessageEnd = GetMessageRight();
	uint32 AlreadyReceived = uint32(ptrdiff_t(DataEnd - MessageEnd));
	if (AlreadyReceived)
	{
		Overspill = { (const uint8*)MessageEnd, AlreadyReceived };
	}

	if (AlreadyReceived < HeaderBufSize)
	{
		GetMutableFree(HeaderBufSize, HeaderBufSize);
		MessageEnd = GetMessageRight();
	}

	Scratch = { (uint8*)MessageEnd, HeaderBufSize };
	
	if (IsChunked())
	{
		check(Remaining == 0);
		State = EState::Prologue;
	}
	else
	{
		Remaining = GetContentLength();
		check(Remaining > 0);
		State = EState::Recv;
	}

	return TryRecv(Dest, Peer);
}

////////////////////////////////////////////////////////////////////////////////
FOutcome FBodyCloak::Recv(FMutableMemoryView Dest, FHttpPeer& Peer)
{
	int64 OverspillSize = Overspill.GetSize();
	if (OverspillSize != 0)
	{
		int64 Size = FMath::Min<int64>(Dest.GetSize(), OverspillSize);
		::memcpy(Dest.GetData(), Overspill.GetData(), Size);
		Dest = Dest.Mid(Size);
		Overspill = Overspill.Mid(Size);
		Remaining -= Size;
		if (Remaining == 0 || Dest.IsEmpty())
		{
			int32 Result = int32(Size);
			return Remaining ? FOutcome::Waiting(Result) : FOutcome::Ok(Result);
		}
	}

	auto* Cursor = (char*)(Dest.GetData());
	uint32 Size = uint32(FMath::Min<int64>(Dest.GetSize(), Remaining));
	FOutcome Outcome = Peer.Recv(Cursor, Size);
	if (Outcome.IsError())
	{
		return Outcome;
	}

	int32 Result = Outcome.GetResult();
	Remaining -= Result;
	if (Remaining < 0)
	{
		return FOutcome::Error("Unexpectedly received too much", int32(Remaining));
	}

	Result += int32(OverspillSize);
	return Remaining ? FOutcome::Waiting(Result) : FOutcome::Ok(Result);
}

////////////////////////////////////////////////////////////////////////////////
FOutcome FBodyCloak::Prologue(FMutableMemoryView Dest, FHttpPeer& Peer)
{
	auto FindHeader = [] (const char* Cursor, int32 Size)
	{
		// Base-16 size
		int32 HexDigLen = 0;
		for (; HexDigLen < Size; ++HexDigLen)
		{
			uint32 c = Cursor[HexDigLen];
			if ((c - '0' >= 10) & (c - 'a' >= 6) & (c - 'A' >= 6))
			{
				break;
			}
			continue;
		}

		int32 Delta = Size - HexDigLen;

		if (HexDigLen == 0)					return FOutcome::Error("Invalid chunk header");
		if (Delta < 1)						return FOutcome::Waiting();
		if (Cursor[HexDigLen] != '\r')		return FOutcome::Error("Chunk extensions are not supported (ERREXT)");
		if (Delta < 2)						return FOutcome::Waiting();
		if (Cursor[HexDigLen + 1] != '\n')	return FOutcome::Error("Invalid chunk CRLF");

		return FOutcome::Ok(HexDigLen + 2);
	};

	const char* Header = nullptr;
	FOutcome Outcome = FOutcome::None();
	int32 HeaderLength = 0;

	uint32 OverspillSize = uint32(Overspill.GetSize());
	if (OverspillSize != 0)
	{
		// We try all the overspill first - we don't know how much we're expecting
		// and overspill could contain both header and all data (thus further recvs
		// could falsely hang us up).
		Header = (char*)Overspill.GetData();

		Outcome = FindHeader(Header, OverspillSize);
		if (Outcome.IsError())
		{
			return Outcome;
		}

		HeaderLength = Outcome.GetResult();
		Overspill = Overspill.Mid(HeaderLength);
	}

	if (HeaderLength == 0)
	{
		char* Cursor = (char*)Scratch.GetData();

		if (OverspillSize != 0)
		{
			check(OverspillSize <= HeaderBufSize);
			std::memmove(Cursor, Overspill.GetData(), OverspillSize);
			Cursor += OverspillSize;
		}

		Outcome = Peer.Recv(Cursor, HeaderBufSize);
		if (!Outcome.IsOk())
		{
			return Outcome;
		}

		Cursor -= OverspillSize;
		OverspillSize += Outcome.GetResult();
		Overspill = { (uint8*)Cursor, OverspillSize };

		Outcome = FindHeader(Cursor, OverspillSize);
		if (!Outcome.IsOk())
		{
			return Outcome;
		}

		Header = Cursor;
		HeaderLength = Outcome.GetResult();
		Overspill = Overspill.Mid(HeaderLength);
	}

	// Read chunk size
	Header += Remaining;
	int64 ChunkSize = CrudeToInt<16>(FAnsiStringView(Header, HeaderLength));
	if (ChunkSize < 0)			return FOutcome::Error("Unparsable chunk size");
	if (ChunkSize > 16 << 20)	return FOutcome::Error("Unacceptable chunk size");

	if (ChunkSize == 0)
	{
		Remaining = EndOfXfer;
		::memset(Scratch.GetData(), 0, CrLfLength);
		State = EState::Epilogue;
		return Epilogue(Dest, Peer);
	}

	Remaining = ChunkSize;
	State = EState::Chunk;
	return Chunk(Dest, Peer);
}

////////////////////////////////////////////////////////////////////////////////
FOutcome FBodyCloak::Chunk(FMutableMemoryView Dest, FHttpPeer& Peer)
{
	check(Remaining != 0);

	Dest = Dest.Left(Remaining);
	FOutcome Outcome = Recv(Dest, Peer);
	if (!Outcome.IsOk())
	{
		return Outcome;
	}

	check(Remaining == 0);
	::memset(Scratch.GetData(), 0, CrLfLength);
	State = EState::Epilogue;

	int32 Result = Outcome.GetResult();
	return FOutcome::Waiting(Result);
}

////////////////////////////////////////////////////////////////////////////////
FOutcome FBodyCloak::Epilogue(FMutableMemoryView Dest, FHttpPeer& Peer)
{
	auto* Cursor = (uint8*)(Scratch.GetData());

	FMutableMemoryView CrLfBuffer(Cursor, CrLfLength);
	if (Cursor[0] != 0)
	{
		CrLfBuffer = { Cursor + 1, 1 };
	}

	check(Remaining <= 0);

	int64 RemainingCache = Remaining;
	Remaining = CrLfBuffer.GetSize();
	FOutcome Outcome = Recv(CrLfBuffer, Peer);
	if (!Outcome.IsOk())
	{
		Remaining = RemainingCache;
		return Outcome;
	}

	if (Cursor[0] != '\r' || Cursor[1] != '\n')
	{
		return FOutcome::Error("Trailing headers are not supported (ERRTRAIL)");
	}

	if (RemainingCache > EndOfXfer)
	{
		State = EState::Prologue;
		return Prologue(Dest, Peer);
	}

	return FOutcome::Ok();
}



#if IAS_HTTP_WITH_PERF

////////////////////////////////////////////////////////////////////////////////
class FStopwatch
{
public:
	uint64	GetInterval(uint32 i) const;
	void	SendStart()		{ Impl(0); }
	void	SendEnd()		{ Impl(1); }
	void	RecvStart()		{ Impl(2); }
	void	RecvEnd()		{ Impl(3); }

private:
	void	Impl(uint32 Index);
	uint64	Samples[4] = {};
	uint32	Counts[2] = {};
};

////////////////////////////////////////////////////////////////////////////////
uint64 FStopwatch::GetInterval(uint32 i) const
{
	if (i >= UE_ARRAY_COUNT(Samples) - 1)
	{
		return 0;
	}
	return Samples[i + 1] - Samples[i];
}

////////////////////////////////////////////////////////////////////////////////
void FStopwatch::Impl(uint32 Index)
{
	if (uint64& Out = Samples[Index]; Out == 0)
	{
		Out = FPlatformTime::Cycles64();
	}
	Counts[Index >> 1] += !(Index & 1);
}

#endif // IAS_HTTP_WITH_PERF



////////////////////////////////////////////////////////////////////////////////
static void Trace(const struct FActivity*, ETrace, uint32);

static FLaneEstate* GActivityTraceEstate = LaneEstate_New({
	.Name = "Iax/Activity",
	.Group = "Iax",
	.Channel = GetIaxTraceChannel(),
	.Weight = 11,
});



////////////////////////////////////////////////////////////////////////////////
struct FActivity
{
	struct FParams
	{
		FAnsiStringView	Method;
		FAnsiStringView	Path;
		FHost*			Host = nullptr;
		char*			Buffer = nullptr;
		uint32			ContentSizeEst = 0;
		uint16			BufferSize = 0;
		bool			bIsKeepAlive = false;
		bool			bAllowChunked = true;
	};

	enum class EStage : int32
	{
		Build			= -1,
		Request			= -2,
		Response		= -3,
		Content			= -4,
		Done			= -5,
		Cancelled		= -6,
		Failed			= -7,
	};

						FActivity(const FParams& Params);
						~FActivity() = default;
	void				AddHeader(FAnsiStringView Key, FAnsiStringView Value);
	FOutcome			Tick(FHttpPeer& Peer, int32* MaxRecvSize=nullptr);
	void				SetSink(FTicketSink&& InSink, UPTRINT Param);
	void				SetDestination(FIoBuffer* InDest);
	void				Cancel();
	void				Done();
	void				Fail(const FOutcome& Outcome);
	EStage				GetStage() const;
	const FBodyCloak*	GetTransaction() const;
	FAnsiStringView		GetMethod() const;
	FAnsiStringView		GetPath() const;
	FHost*				GetHost() const;
	void				EnumerateHeaders(FResponse::FHeaderSink HeaderSink) const;
	UPTRINT				GetSinkParam() const;
	FIoBuffer&			GetContent() const;
	uint32				GetRemainingKiB() const;
	FOutcome			GetError() const;

#if IAS_HTTP_WITH_PERF
	const FStopwatch&	GetStopwatch() const;
#endif

private:
	enum class EState : uint8
	{
		Build,
		Send,
		RecvMessage,
		RecvStream,
		RecvContent,
		RecvDone,
		Completed,
		Cancelled,
		Failed,
		_Num,
	};

	void				CallSink();
	void				ChangeState(EState InState);
	FOutcome			Transact(FHttpPeer& Peer);
	FOutcome			Send(FHttpPeer& Peer);
	FOutcome			RecvMessage(FHttpPeer& Peer);
	FOutcome			RecvContent(FHttpPeer& Peer, int32& MaxRecvSize);
	FOutcome			RecvStream(FHttpPeer& Peer, int32& MaxRecvSize);
	FOutcome			Recv(FHttpPeer& Peer, int32& MaxRecvSize);

	EState				State = EState::Build;
	uint8				bAllowChunked : 1;
	uint8				_Unused : 3;
	uint8				LengthScore : 4;
	uint8				MethodOffset;
	uint8				PathOffset;
	uint16				PathLength;
	uint16				HeaderCount = 0;
#if IAS_HTTP_WITH_PERF
	FStopwatch			Stopwatch;
#endif
	union {
		FHost*			Host;
		FIoBuffer*		Dest;
		UPTRINT			Error;
	};
	UPTRINT				SinkParam;
	FTicketSink			Sink;
	FBodyCloak			Transaction;

	struct FHeaderRecord
	{
		int16			Key;
		uint16			ValueLength;
		char			Data[];
	};

	friend void Trace(const FActivity*, ETrace, uint32);

	UE_NONCOPYABLE(FActivity);
};

////////////////////////////////////////////////////////////////////////////////
FActivity::FActivity(const FParams& Params)
: bAllowChunked(Params.bAllowChunked)
, Host(Params.Host)
, Transaction(Params.Buffer, Params.BufferSize)
{
	check(Host != nullptr);

	// Make a copy of data.
	FAnsiStringView Path = Params.Path.IsEmpty() ? "/" : Params.Path;
	check(Path[0] == '/');

	auto Copy = [this] (FAnsiStringView Value)
	{
		uint32 Length = uint32(Value.Len());
		char* Ptr = Transaction.Alloc<char>(Length);
		std::memcpy(Ptr, Value.GetData(), Length);
		uint32 Ret = uint32(ptrdiff_t(Ptr - Transaction.GetData()));
		check(Ret <= 255);
		return uint8(Ret);
	};

	MethodOffset = Copy(Params.Method);
	PathOffset = Copy(Path);
	PathLength = uint16(Path.Len());

	// Calculate a length score.
	uint32 ContentEstKiB = (Params.ContentSizeEst + 1023) >> 10;
	uint32 Pow2 = FMath::FloorLog2(uint32(ContentEstKiB));
	Pow2 = FMath::Min(Pow2, 15u);
	LengthScore = uint8(Pow2);
}

////////////////////////////////////////////////////////////////////////////////
void FActivity::AddHeader(FAnsiStringView Key, FAnsiStringView Value)
{
	check(State == EState::Build);

	check(HeaderCount < 0xffff);
	HeaderCount++;

	static_assert(alignof(FHeaderRecord) == alignof(uint16));
	uint32 Count = sizeof(FHeaderRecord) + Key.Len() + Value.Len();
	Count = (Count + sizeof(uint16) - 1) / sizeof(uint16);
	auto* Record = (FHeaderRecord*)(Transaction.Alloc<uint16>(Count));

	Record->Key = int16(Key.Len());
	Record->ValueLength = int16(Value.Len());

	char* Cursor = Record->Data;
	std::memcpy(Cursor, Key.GetData(), Key.Len());
	std::memcpy(Cursor + Key.Len(), Value.GetData(), Value.Len());
}

////////////////////////////////////////////////////////////////////////////////
void FActivity::SetSink(FTicketSink&& InSink, UPTRINT Param)
{
	Sink = MoveTemp(InSink);
	SinkParam = Param;
}

////////////////////////////////////////////////////////////////////////////////
void FActivity::SetDestination(FIoBuffer* InDest)
{
	Dest = InDest;
}

////////////////////////////////////////////////////////////////////////////////
void FActivity::Cancel()
{
	if (State >= EState::Completed)
	{
		return;
	}

	ChangeState(EState::Cancelled);
	CallSink();
}

////////////////////////////////////////////////////////////////////////////////
void FActivity::Done()
{
	ChangeState(EState::RecvDone);
	CallSink();
	ChangeState(EState::Completed);
}

////////////////////////////////////////////////////////////////////////////////
void FActivity::Fail(const FOutcome& Outcome)
{
	if (State == EState::Failed)
	{
		return;
	}

	static_assert(sizeof(Outcome) == sizeof(Error));
	std::memcpy(&Error, &Outcome, sizeof(Error));

	ChangeState(EState::Failed);
	CallSink();
}

////////////////////////////////////////////////////////////////////////////////
void FActivity::ChangeState(EState InState)
{
	Trace(this, ETrace::StateChange, uint32(InState));

	check(State != InState);
	State = InState;
}

////////////////////////////////////////////////////////////////////////////////
void FActivity::CallSink()
{
	static uint32 Scope = LaneTrace_NewScope("Iax/Sink");
	FLaneTrace* Lane = LaneEstate_Lookup(GActivityTraceEstate, this);
	FLaneTraceScope _(Lane, Scope);

	FTicketStatus& SinkArg = *(FTicketStatus*)this;
	Sink(SinkArg);
}

////////////////////////////////////////////////////////////////////////////////
FActivity::EStage FActivity::GetStage() const
{
	switch (State)
	{
	case EState::Build:			return EStage::Build;
	case EState::Send:
	case EState::RecvMessage:	return EStage::Response;
	case EState::RecvContent:
	case EState::RecvStream:
	case EState::RecvDone:		return EStage::Content;
	case EState::Completed:		return EStage::Done;
	case EState::Cancelled:		return EStage::Cancelled;
	case EState::Failed:		return EStage::Failed;
	default:					break;
	}
	return EStage::Failed;
}

////////////////////////////////////////////////////////////////////////////////
const FBodyCloak* FActivity::GetTransaction() const
{
	check(State >= EState::Send && State <= EState::Completed);
	return &Transaction;
}

////////////////////////////////////////////////////////////////////////////////
FAnsiStringView FActivity::GetMethod() const
{
	return { Transaction.GetData() + MethodOffset, PathOffset - MethodOffset };
}

////////////////////////////////////////////////////////////////////////////////
FAnsiStringView FActivity::GetPath() const
{
	return { Transaction.GetData() + PathOffset, PathLength };
}

////////////////////////////////////////////////////////////////////////////////
FHost* FActivity::GetHost() const
{
	check(State <= EState::RecvMessage);
	return Host;
}

////////////////////////////////////////////////////////////////////////////////
void FActivity::EnumerateHeaders(FResponse::FHeaderSink HeaderSink) const
{
	UPTRINT RecordAddr = uint32(PathOffset) + uint32(PathLength);
	for (uint32 i = 0, n = HeaderCount; i < n; ++i)
	{
		RecordAddr = (RecordAddr + alignof(FHeaderRecord) - 1) & ~(alignof(FHeaderRecord) - 1);
		const auto* Record = (FHeaderRecord*)(Transaction.GetData() + RecordAddr);

		FAnsiStringView Key(Record->Data, Record->Key);
		FAnsiStringView Value(Record->Data + Record->Key, Record->ValueLength);
		HeaderSink(Key, Value);

		RecordAddr += sizeof(FHeaderRecord) + Record->Key + Record->ValueLength;
	}
}

////////////////////////////////////////////////////////////////////////////////
UPTRINT FActivity::GetSinkParam() const
{
	return SinkParam;
}

////////////////////////////////////////////////////////////////////////////////
FIoBuffer& FActivity::GetContent() const
{
	check(State == EState::RecvContent || State == EState::RecvStream);
	return *Dest;
}

////////////////////////////////////////////////////////////////////////////////
uint32 FActivity::GetRemainingKiB() const
{
	if (State <= EState::RecvStream)  return MAX_uint32;
	if (State >  EState::RecvContent) return 0;
	return uint32(Transaction.GetRemaining() >> 10);
}

////////////////////////////////////////////////////////////////////////////////
FOutcome FActivity::GetError() const
{
	FOutcome Outcome = FOutcome::None();
	void* Ptr = &Outcome;
	std::memcpy(Ptr, &Error, sizeof(Outcome));
	return Outcome;
}

////////////////////////////////////////////////////////////////////////////////
#if IAS_HTTP_WITH_PERF
const FStopwatch& FActivity::GetStopwatch() const
{
	return Stopwatch;
}
#endif // IAS_HTTP_WITH_PERF

////////////////////////////////////////////////////////////////////////////////
FOutcome FActivity::Transact(FHttpPeer& Peer)
{
	Transaction.Begin(GetMethod(), GetPath());

	Transaction.AddHeader("Host", GetHost()->GetHostName());

	// HTTP/1.1 is persistent by default thus "Connection" header isn't required
	if (!GetHost()->IsPooled())
	{
		Transaction.AddHeader("Connection", "close");
	}

	EnumerateHeaders([this] (FAnsiStringView Key, FAnsiStringView Value)
	{
		Transaction.AddHeader(Key, Value);
		return true;
	});

	Transaction.End();
	ChangeState(EState::Send);
	return FOutcome::Ok();
}

////////////////////////////////////////////////////////////////////////////////
FOutcome FActivity::Send(FHttpPeer& Peer)
{
#if IAS_HTTP_WITH_PERF
	Stopwatch.SendStart();
#endif

	TRACE_CPUPROFILER_EVENT_SCOPE(IasHttp::DoSend);

	FOutcome Outcome = Transaction.TrySendRequest(Peer);
	if (Outcome.IsError())
	{
		Fail(Outcome);
		return Outcome;
	}

	if (Outcome.IsWaiting())
	{
		return Outcome;
	}

	check(Outcome.IsOk());

#if IAS_HTTP_WITH_PERF
	Stopwatch.SendEnd();
#endif

	ChangeState(EState::RecvMessage);
	return FOutcome::Ok(int32(EStage::Request));
}

////////////////////////////////////////////////////////////////////////////////
FOutcome FActivity::RecvMessage(FHttpPeer& Peer)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(IasHttp::DoRecvMessage);
	Trace(this, ETrace::StateChange, uint32(State));

#if IAS_HTTP_WITH_PERF
	Stopwatch.RecvStart();
#endif

	FOutcome Outcome = Transaction.TryRecvResponse(Peer);
	if (Outcome.IsError())
	{
		Fail(Outcome);
		return Outcome;
	}

	if (Outcome.IsWaiting())
	{
		return Outcome;
	}

	check(Outcome.IsOk());

	bool bChunked = Transaction.IsChunked();
	int64 ContentLength = Transaction.GetContentLength();

	// Validate that the server's told us how and how much it will transmit
	if (bChunked)
	{
		if (bAllowChunked == 0)
		{
			Outcome = FOutcome::Error("Chunked transfer encoding disabled (ERRNOCHUNK)");
			Fail(Outcome);
			return Outcome;
		}
	}

	// Call out to the sink to get a content destination
	FIoBuffer* PriorDest = Dest; // to retain unioned Host ptr (redirect uses it in sink)
	CallSink();

	// Check the user gave us a destination for content
	if (Transaction.HasBody())
	{
		if (Dest == PriorDest)
		{
			Outcome = FOutcome::Error("User did not provide a destination buffer");
			Fail(Outcome);
			return Outcome;
		}

		// The user seems to have forgotten something. Let's help them along
		if (int32 DestSize = int32(Dest->GetSize()); DestSize == 0)
		{
			static const uint32 DefaultChunkSize = 4 << 10;
			uint32 Size = bChunked ? DefaultChunkSize : uint32(ContentLength);
			*Dest = FIoBuffer(Size);
		}
		else if (!bChunked && DestSize < ContentLength)
		{
			// todo: support piece-wise transfer of content (a la chunked).
			Outcome = FOutcome::Error("Destination buffer too small");
			Fail(Outcome);
			return Outcome;
		}
		else if (enum { MinStreamBuf = 256 }; bChunked && DestSize < MinStreamBuf)
		{
			*Dest = FIoBuffer(MinStreamBuf);
		}
	}

	// HEAD methods
	if (!Transaction.HasBody())
	{
		ChangeState(EState::RecvDone);
		return FOutcome::Ok(int32(EStage::Content));
	}

	// We're all set to go and get content
	check(Dest != nullptr);
	auto NextState = bChunked ? EState::RecvStream : EState::RecvContent;
	ChangeState(NextState);
	return FOutcome::Ok(int32(EStage::Response));
}

////////////////////////////////////////////////////////////////////////////////
FOutcome FActivity::RecvContent(FHttpPeer& Peer, int32& MaxRecvSize)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(IasHttp::DoRecvContent);

	int64 Remaining = Transaction.GetRemaining();

	FMutableMemoryView View = Dest->GetMutableView();
	View = View.Right(Remaining).Left(MaxRecvSize);

	FOutcome Outcome = Transaction.TryRecv(View, Peer);
	if (Outcome.IsError())
	{
		Fail(Outcome);
		return Outcome;
	}

	MaxRecvSize -= Outcome.GetResult();

	if (Outcome.IsWaiting())
	{
		return Outcome;
	}

#if IAS_HTTP_WITH_PERF
	Stopwatch.RecvEnd();
#endif

	Done();
	return FOutcome::Ok(int32(EStage::Content));
}

////////////////////////////////////////////////////////////////////////////////
FOutcome FActivity::RecvStream(FHttpPeer& Peer, int32& MaxRecvSize)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(IasHttp::DoRecvStream);

	FMutableMemoryView View = Dest->GetMutableView();
	View = View.Left(MaxRecvSize);
	MaxRecvSize -= int32(View.GetSize());

	FOutcome Outcome = Transaction.TryRecv(View, Peer);
	if (Outcome.IsError())
	{
		Fail(Outcome);
		return Outcome;
	}

	int32 Result = Outcome.GetResult();

	if (Result != 0)
	{
		// Temporarily clamp IoBuffer so if the sink does GetView/GetSize() it
		// represents actual content and not the underlying working buffer.
		FIoBuffer& Outer = *Dest;

		FMemoryView SliceView = Outer.GetView();
		SliceView = SliceView.Left(Result);
		FIoBuffer Slice(SliceView, Outer);

		Swap(Outer, Slice);
		CallSink();
		Swap(Outer, Slice);
	}

	if (!Outcome.IsOk())
	{
		check(Outcome.IsWaiting());
		return Outcome;
	}

#if IAS_HTTP_WITH_PERF
	Stopwatch.RecvEnd();
#endif

	*Dest = FIoBuffer();

	Done();
	return FOutcome::Ok(int32(EStage::Content));
}

////////////////////////////////////////////////////////////////////////////////
FOutcome FActivity::Recv(FHttpPeer& Peer, int32& MaxRecvSize)
{
	check(State >= EState::RecvMessage && State < EState::RecvDone);

	if (State == EState::RecvMessage)	return RecvMessage(Peer);
	if (State == EState::RecvContent)	return RecvContent(Peer, MaxRecvSize);
	if (State == EState::RecvStream)	return RecvStream(Peer, MaxRecvSize); //-V547
	
	check(false); // it is not expected that we'll get here
	return FOutcome::Error("unreachable");
}

////////////////////////////////////////////////////////////////////////////////
FOutcome FActivity::Tick(FHttpPeer& Peer, int32* MaxRecvSize)
{
	if (State == EState::Build)
	{
		FOutcome Outcome = Transact(Peer);
		if (!Outcome.IsOk())
		{
			return Outcome;
		}
	}

	if (State == EState::Send)
	{
		return Send(Peer);
	}

	check(State > EState::Send && State < EState::RecvDone);
	check(MaxRecvSize != nullptr);
	return Recv(Peer, *MaxRecvSize);
}



////////////////////////////////////////////////////////////////////////////////
static void Trace(const struct FActivity* Activity, ETrace Action, uint32 Param)
{
	if (Action == ETrace::ActivityCreate)
	{
		static uint32 ActScopes[16] = {};
		if (ActScopes[0] == 0)
		{
			ActScopes[0] = LaneTrace_NewScope("Iax/Activity");

			TAnsiStringBuilder<32> Builder;
			for (int32 i = 1, n = UE_ARRAY_COUNT(ActScopes); i < n; ++i)
			{
				Builder.Reset();
				Builder << "Iax/Activity_";
				Builder << (1ull << (i - 1));
				ActScopes[i] = LaneTrace_NewScope(Builder);
			}
		}

		FLaneTrace* Lane = LaneEstate_Build(GActivityTraceEstate, Activity);
		LaneTrace_Enter(Lane, ActScopes[Activity->LengthScore]);
		return;
	}

	if (Action == ETrace::ActivityDestroy)
	{
		LaneEstate_Demolish(GActivityTraceEstate, Activity);
		return;
	}

	FLaneTrace* Lane = LaneEstate_Lookup(GActivityTraceEstate, Activity);

	if (Action == ETrace::StateChange)
	{
		static constexpr FAnsiStringView StateNames[] = {
			"Iax/Build",
			"Iax/WaitForSocket",
			"Iax/WaitResponse",
			"Iax/RecvStream",
			"Iax/RecvContent",
			"Iax/RecvDone",
			"Iax/Completed",
			"Iax/Cancelled",
			"Iax/Failed",
		};
		static_assert(UE_ARRAY_COUNT(StateNames) == uint32(FActivity::EState::_Num));
		static uint32 StateScopes[UE_ARRAY_COUNT(StateNames)] = {};
		if (StateScopes[0] == 0)
		{
			for (int32 i = 0; FAnsiStringView Name : StateNames)
			{
				StateScopes[i++] = LaneTrace_NewScope(Name);
			}
		}

		uint32 Scope = StateScopes[Param];
		if (Param == uint32(FActivity::EState::Build))
		{
			LaneTrace_Enter(Lane, Scope);
		}
		else
		{
			LaneTrace_Change(Lane, Scope);
		}

		return;
	}
}

} // namespace UE::IoStore::HTTP
