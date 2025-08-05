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
	FAnsiStringView	GetMethod() const;
	void			EnumerateHeaders(FResponse::FHeaderSink Sink) const;
	FOutcome		TrySendRequest(FHttpPeer& Peer);

private:
	FRequestCloak&	operator << (FAnsiStringView Value);
	uint16			HeaderLeft;
	uint16			AlreadySent = 0;
	int16			HeaderRight = -1;
	int8			MethodLength = -1;
};

////////////////////////////////////////////////////////////////////////////////
FAnsiStringView FRequestCloak::GetMethod() const
{
	check(MethodLength > 0);
	return FAnsiStringView(GetData(), MethodLength);
}

////////////////////////////////////////////////////////////////////////////////
void FRequestCloak::EnumerateHeaders(FResponse::FHeaderSink Sink) const
{
	check(HeaderRight >= 2);
	int32 HeaderLength = HeaderRight - HeaderLeft;
	FAnsiStringView Headers(GetData() + HeaderLeft, HeaderLength);
	UE::IoStore::HTTP::EnumerateHeaders(Headers, Sink);
}

////////////////////////////////////////////////////////////////////////////////
void FRequestCloak::Begin(FAnsiStringView Method, FAnsiStringView Path)
{
	check(MethodLength < 0);
	*this << Method << " " << Path << " HTTP/1.1" "\r\n";
	MethodLength = int8(Method.Len());
	HeaderLeft = uint16(GetSize());
}

////////////////////////////////////////////////////////////////////////////////
void FRequestCloak::AddHeader(FAnsiStringView Key, FAnsiStringView Value)
{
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
	const char*		TEMP_GetMessageRight() const;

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
const char* FResponseCloak::TEMP_GetMessageRight() const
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
	bHasBody &= !GetMethod().Equals("HEAD", ESearchCase::IgnoreCase);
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

	FOutcome	TryRecv(FMutableMemoryView Dest, FHttpPeer& Peer);

private:
	enum class EState : uint8 { Init, Recv, Done };

	FOutcome	Init(FMutableMemoryView Dest, FHttpPeer& Peer);
	FOutcome	Recv(FMutableMemoryView Dest, FHttpPeer& Peer);
	FMemoryView	Overspill;
	int64		Remaining = 0;
	EState		State = EState::Init;
};

////////////////////////////////////////////////////////////////////////////////
FOutcome FBodyCloak::TryRecv(FMutableMemoryView Dest, FHttpPeer& Peer)
{
	FOutcome Outcome = FOutcome::None();

	switch (State)
	{
	case EState::Init:		Outcome = Init(Dest, Peer); break;
	case EState::Recv:		Outcome = Recv(Dest, Peer); break;
	case EState::Done:		Outcome = FOutcome::Error("Transaction is complete"); break;
	}

	if (Outcome.IsOk())
	{
		State = EState::Done;
	}

	return Outcome;
}

////////////////////////////////////////////////////////////////////////////////
FOutcome FBodyCloak::Init(FMutableMemoryView Dest, FHttpPeer& Peer)
{
	const char* DataEnd = GetData() + GetSize();
	const char* MessageEnd = TEMP_GetMessageRight();
	uint32 AlreadyReceived = uint32(ptrdiff_t(DataEnd - MessageEnd));
	if (AlreadyReceived)
	{
		Overspill = { (const uint8*)MessageEnd, AlreadyReceived };
	}
	
	Remaining = GetContentLength();
	check(Remaining > 0);
	State = EState::Recv;
	return Recv(Dest, Peer);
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
		FHost*			Host = nullptr;
		char*			Buffer = nullptr;
		uint16			BufferSize = 0;
		bool			bIsKeepAlive = false;
		bool			bFollow30x = false;
		bool			bAllowChunked = true;
		uint32			ContentSizeEst = 0;
	};

						FActivity() = default;
						FActivity(const FParams& Params);
						~FActivity() = default;
	void				SetSink(FTicketSink&& InSink, UPTRINT Param);
	void				SetDestination(FIoBuffer* InDest);
	FHost*				GetHost() const;
	uint32				GetIndex() const;
	uint64				GetTicket() const;
	UPTRINT				GetSinkParam() const;
	FIoBuffer&			GetContent() const;
	const char*			GetErrorReason() const;
	uint32				GetErrorCode() const;

#if IAS_HTTP_WITH_PERF
	const FStopwatch&	GetStopwatch() const;
#endif

	enum class EState : uint8
	{
		None,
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

	int8				Slot = -1;
	EState				State = EState::None;
	uint8				IsKeepAlive : 1;
	uint8				NoContent : 1;
	uint8				bFollow30x : 1;
	uint8				bAllowChunked : 1;
	uint8				LengthScore : 4;
	uint32				StateParam = 0;
#if IAS_HTTP_WITH_PERF
	FStopwatch			Stopwatch;
#endif
	union {
		FHost*			Host;
		FIoBuffer*		Dest;
		const char*		ErrorReason;
	};
	UPTRINT				SinkParam;
	FTicketSink			Sink;
	FBodyCloak			Buffer;
};

////////////////////////////////////////////////////////////////////////////////
FActivity::FActivity(const FParams& Params)
: IsKeepAlive(Params.bIsKeepAlive)
, bFollow30x(Params.bFollow30x)
, bAllowChunked(Params.bAllowChunked)
, Host(Params.Host)
, Buffer(Params.Buffer, Params.BufferSize)
{
	check(Host != nullptr);
	uint32 ContentEstKiB = (Params.ContentSizeEst + 1023) >> 10;
	uint32 Pow2 = FMath::FloorLog2(uint32(ContentEstKiB));
	Pow2 = FMath::Min(Pow2, 15u);
	LengthScore = uint8(Pow2);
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
FHost* FActivity::GetHost() const
{
	check(State <= EState::RecvMessage);
	return Host;
}

////////////////////////////////////////////////////////////////////////////////
uint32 FActivity::GetIndex() const
{
	return Slot;
}

////////////////////////////////////////////////////////////////////////////////
uint64 FActivity::GetTicket() const
{
	return 1ull << Slot;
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
const char* FActivity::GetErrorReason() const
{
	check(State == EState::Failed);
	return ErrorReason;
}

////////////////////////////////////////////////////////////////////////////////
uint32 FActivity::GetErrorCode() const
{
	check(State == EState::Failed);
	return uint32(StateParam);
}

////////////////////////////////////////////////////////////////////////////////
#if IAS_HTTP_WITH_PERF
const FStopwatch& FActivity::GetStopwatch() const
{
	return Stopwatch;
}
#endif // IAS_HTTP_WITH_PERF



////////////////////////////////////////////////////////////////////////////////
static void Activity_ChangeState(FActivity* Activity, FActivity::EState InState, uint32 Param=0)
{
	Trace(Activity, ETrace::StateChange, uint32(InState));

	check(Activity->State != InState);
	Activity->State = InState;
	Activity->StateParam = Param;
}

////////////////////////////////////////////////////////////////////////////////
static int32 Activity_Rewind(FActivity* Activity)
{
	using EState = FActivity::EState;

	if (Activity->State == EState::Send)
	{
		Activity->StateParam = 0;
		return 0;
	}

	if (Activity->State == EState::RecvMessage)
	{
		Activity->Buffer.Resize(Activity->StateParam);
		Activity_ChangeState(Activity, EState::Send);
		return 1;
	}

	return -1;
}

////////////////////////////////////////////////////////////////////////////////
static uint32 Activity_RemainingKiB(FActivity* Activity)
{
	if (Activity->State <= FActivity::EState::RecvStream)  return MAX_uint32;
	if (Activity->State >  FActivity::EState::RecvContent) return 0;

	uint32 ContentLength = uint32(Activity->Buffer.GetContentLength());
	check(Activity->StateParam <= ContentLength);
	return (ContentLength - Activity->StateParam) >> 10;
}

////////////////////////////////////////////////////////////////////////////////
static void Activity_CallSink(FActivity* Activity)
{
	static uint32 Scope = LaneTrace_NewScope("Iax/Sink");
	FLaneTrace* Lane = LaneEstate_Lookup(GActivityTraceEstate, Activity);
	FLaneTraceScope _(Lane, Scope);

	FTicketStatus& SinkArg = *(FTicketStatus*)Activity;
	Activity->Sink(SinkArg);
}

////////////////////////////////////////////////////////////////////////////////
static FActivity* Activity_Alloc(uint32 BufferSize)
{
	BufferSize = (BufferSize + 15) & ~15;

	uint32 Size = BufferSize + sizeof(FActivity);
	auto* Activity = (FActivity*)FMemory::Malloc(Size, alignof(FActivity));

	new (Activity) FActivity();

	auto* Scratch = (char*)(Activity + 1);
	uint32 ScratchSize = BufferSize;
	Activity->Buffer = decltype(Activity->Buffer)(Scratch, ScratchSize);

	return Activity;
}

////////////////////////////////////////////////////////////////////////////////
static void Activity_Free(FActivity* Activity)
{
	Trace(Activity, ETrace::ActivityDestroy, 0);

	Activity->~FActivity();
	FMemory::Free(Activity);
}

////////////////////////////////////////////////////////////////////////////////
static void Activity_SetError(FActivity* Activity, const char* Reason, int32 Code=-1)
{
	Activity->IsKeepAlive = 0;
	Activity->ErrorReason = Reason;

	Code = (Code < 0) ? LastSocketResult() : Code;
	Activity_ChangeState(Activity, FActivity::EState::Failed, Code);
}

////////////////////////////////////////////////////////////////////////////////
static void Activity_SetError(FActivity* Activity, const FOutcome& Outcome)
{
	Activity_SetError(Activity, Outcome.GetMessage().GetData(), Outcome.GetErrorCode());
}

////////////////////////////////////////////////////////////////////////////////
static void Activity_SetScore(FActivity* Activity, uint32 ContentSizeEst)
{
	if (ContentSizeEst == 0)
	{
		Activity->LengthScore = 0;
		return;
	}

	uint32 ContentEstKiB = (ContentSizeEst + 1023) >> 10;
	uint32 Pow2 = FMath::FloorLog2(uint32(ContentEstKiB));
	Pow2 = FMath::Min(Pow2, 15u);
	Activity->LengthScore = uint8(Pow2);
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
			"Iax/None",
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
