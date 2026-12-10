// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Nghttp2/Nghttp2Connection.h"
#include "GrpcCore/GrpcCoreModule.h"
#include "Nghttp2/Nghttp2Stream.h"
#include "GrpcCore/GrpcHeaders.h"
#include "GrpcCoreNghttp2/GrpcCoreNghttp2Module.h"
#include "Threading/GrpcTransportThread.h"
#include "Containers/StringConv.h"
#include "HAL/CriticalSection.h"
#include "Misc/ScopeLock.h"

#include <atomic>

namespace UE::Grpc::Nghttp2
{

// ---------------------------------------------------------------------------------------------------
// Process-wide nghttp2 client callbacks (built once, lazily; freed at module shutdown via
// ReleaseClientCallbacks()). Mirrors IoStore HttpClient's file-static FStaticsNg pattern. Connections are created
// on the game thread and on the transport thread, so the lazy build is guarded (double-checked under a lock).
// ---------------------------------------------------------------------------------------------------
static std::atomic<nghttp2_session_callbacks*> GClientCallbacks{nullptr};

static FCriticalSection& GetClientCallbacksMutex()
{
	static FCriticalSection Mutex; // function-local static: initialization is thread-safe
	return Mutex;
}

static nghttp2_session_callbacks* GetClientCallbacks()
{
	if (nghttp2_session_callbacks* Existing = GClientCallbacks.load(std::memory_order_acquire))
	{
		return Existing;
	}
	FScopeLock Lock(&GetClientCallbacksMutex());
	if (GClientCallbacks.load(std::memory_order_relaxed) == nullptr)
	{
		nghttp2_session_callbacks* Callbacks = nullptr;
		nghttp2_session_callbacks_new(&Callbacks);

		nghttp2_session_callbacks_set_on_begin_headers_callback(Callbacks, &FNghttp2Connection::OnBeginHeaders);
		nghttp2_session_callbacks_set_on_header_callback2(Callbacks, &FNghttp2Connection::OnHeaderCallback);
		nghttp2_session_callbacks_set_on_frame_recv_callback(Callbacks, &FNghttp2Connection::OnFrameRecv);
		nghttp2_session_callbacks_set_on_data_chunk_recv_callback(Callbacks, &FNghttp2Connection::OnDataChunkRecv);
		nghttp2_session_callbacks_set_on_stream_close_callback(Callbacks, &FNghttp2Connection::OnStreamClose);

		GClientCallbacks.store(Callbacks, std::memory_order_release);
	}
	return GClientCallbacks.load(std::memory_order_relaxed);
}

void ReleaseClientCallbacks()
{
	FScopeLock Lock(&GetClientCallbacksMutex());
	if (nghttp2_session_callbacks* Callbacks = GClientCallbacks.exchange(nullptr))
	{
		nghttp2_session_callbacks_del(Callbacks);
	}
}

// A byte-transport result as a log detail: its message (or Fallback) and its code when set.
static FString DescribeByteResult(const FGrpcByteResult& Result, const TCHAR* Fallback)
{
	const TCHAR* Message = Result.Message != nullptr ? Result.Message : Fallback;
	FString Text = Result.Code != 0 ? FString::Printf(TEXT("%s (code %d)"), Message, Result.Code) : FString(Message);
	if (Result.NativeCode != 0)
	{
		Text += FString::Printf(TEXT(" (native error 0x%x)"), Result.NativeCode);
	}
	return Text;
}

// ---------------------------------------------------------------------------------------------------
// Construction / lifecycle
// ---------------------------------------------------------------------------------------------------

TSharedRef<FNghttp2Connection, ESPMode::ThreadSafe> FNghttp2Connection::Create(
	const TSharedRef<IGrpcByteTransport, ESPMode::ThreadSafe>& InByteTransport,
	const FString& InHost, uint16 InPort, const FString& InAuthority, const FString& InScheme,
	const FGrpcConnectionPolicy& InPolicy, FOnStateChanged InOnStateChanged, TSharedRef<IGrpcPumpHost> InPumpHost,
	FOnTooManyPings InOnTooManyPings, int32 InFailedAttemptsBefore)
{
	LLM_SCOPE_BYTAG(GrpcCore);
	TSharedRef<FNghttp2Connection, ESPMode::ThreadSafe> Connection = MakeShareable(
		new FNghttp2Connection(InByteTransport, InHost, InPort, InAuthority, InScheme, InPolicy, MoveTemp(InOnStateChanged), MoveTemp(InPumpHost)));
	Connection->FailedAttemptsBefore = InFailedAttemptsBefore;
	Connection->OnTooManyPings = MoveTemp(InOnTooManyPings); // before Initialize: no frame can arrive earlier
	Connection->Initialize();
	return Connection;
}

FNghttp2Connection::FNghttp2Connection(
	const TSharedRef<IGrpcByteTransport, ESPMode::ThreadSafe>& InByteTransport,
	const FString& InHost, uint16 InPort, const FString& InAuthority, const FString& InScheme,
	const FGrpcConnectionPolicy& InPolicy, FOnStateChanged InOnStateChanged, TSharedRef<IGrpcPumpHost> InPumpHost)
	: ByteTransport(InByteTransport)
	, Host(InHost)
	, Authority(InAuthority)
	, Scheme(InScheme)
	, Port(InPort)
	, OnStateChanged(MoveTemp(InOnStateChanged))
	, Policy(InPolicy)
	, PumpHost(MoveTemp(InPumpHost))
{
	FMemory::Memzero(RecvBuffer, sizeof(RecvBuffer));
}

void FNghttp2Connection::Initialize()
{
	// Build the client session with the FMemory allocator + the shared callbacks. user_data == this.
	// Receive flow control is manual (no automatic WINDOW_UPDATE): DATA is acknowledged with
	// nghttp2_session_consume once it reached the call's completion context (see OnDataChunkRecv and
	// ConsumeReceivedBytes), so a completion context that does not drain bounds what the peer may send.
	nghttp2_option* Option = nullptr;
	if (nghttp2_option_new(&Option) == 0)
	{
		nghttp2_option_set_no_auto_window_update(Option, 1);
	}
	const int Result = nghttp2_session_client_new3(
		&Session, GetClientCallbacks(), this, Option, &GetNghttp2Allocator());
	bManualWindowUpdate = Option != nullptr;
	if (Option != nullptr)
	{
		nghttp2_option_del(Option);
	}
	if (Result != 0 || Session == nullptr)
	{
		FailConnection(TEXT("nghttp2_session_client_new3 failed"), ANSI_TO_TCHAR(nghttp2_strerror(Result)));
		return;
	}

	nghttp2_session_set_local_window_size(Session, NGHTTP2_FLAG_NONE, 0, GrpcConnectionRecvWindowSize);

	// Queue connection SETTINGS (ENABLE_PUSH=0; window + frame sizes per IoStore; the received header list
	// limit enforced in OnHeaderCallback). These bytes flush via PumpSend once the byte-transport reaches
	// Connected. MAX_FRAME_SIZE stays 256 KiB: header blocks are decoded field by field (the cap bounds what is
	// kept) and DATA reaches OnDataChunkRecv in read-sized chunks, so a large frame size does not grow memory.
	const nghttp2_settings_entry Settings[] = {
		{ NGHTTP2_SETTINGS_INITIAL_WINDOW_SIZE,   GrpcRecvWindowSize },
		{ NGHTTP2_SETTINGS_MAX_FRAME_SIZE,        GrpcRecvWindowSize >> 2 },
		{ NGHTTP2_SETTINGS_ENABLE_PUSH,           0 },
		{ NGHTTP2_SETTINGS_MAX_HEADER_LIST_SIZE,  GrpcMaxHeaderListSize },
	};
	nghttp2_submit_settings(Session, NGHTTP2_FLAG_NONE, Settings, UE_ARRAY_COUNT(Settings));
	bSettingsSubmitted = true;

	// Kick off the async connect and register the pump. The pump captures a TWeakPtr so it does not
	// keep the connection alive on its own; it unregisters when the connection is destroyed/shutdown.
	// The wake callback first: the async DNS completion (any thread, or inline in Connect) must wake a transport
	// thread that sleeps with no socket for this connection.
	ByteTransport->SetWakeCallback(PumpHost->MakeWakeCallback());
	ByteTransport->Connect(Host, Port, Authority);
	SetState(EGrpcConnectivityState::Connecting);

	TWeakPtr<FNghttp2Connection, ESPMode::ThreadSafe> WeakSelf = AsShared();
	LastPumpNow = PumpHost->NowSeconds();
	PumpHandle = PumpHost->AddPump(
		[WeakSelf](double Now) -> bool
		{
			TSharedPtr<FNghttp2Connection, ESPMode::ThreadSafe> Self = WeakSelf.Pin();
			if (!Self.IsValid())
			{
				return false; // connection gone: unregister
			}
			const float DeltaTime = float(Now - Self->LastPumpNow);
			Self->LastPumpNow = Now;
			return Self->Tick(DeltaTime);
		});
}

FNghttp2Connection::~FNghttp2Connection()
{
	// The byte transport (and its socket) dies with this object: its socket must not stay in the poll set. On the host
	// thread, clearing the interest and removing the pump here take effect at once. Off the host thread both calls
	// are deferred or ignored (SetPumpInterest is a no-op there, RemovePump only flags the pump), so the socket would
	// stay in the next wait: safety then rests on Shutdown/FailConnection having cleared the interest on the host
	// thread earlier (ClearPumpInterestAndWake), which every TransportThread-mode release path does.
	checkSlow(!PumpHandle.IsValid() || PumpHost->IsCurrent() || bShutdown || bFailed);
	PumpHost->SetPumpInterest(PumpHandle, FGrpcSocketInterest());
	PumpHost->RemovePump(PumpHandle);
	PumpHandle.Reset();
	if (Session != nullptr)
	{
		nghttp2_session_del(Session);
		Session = nullptr;
	}
}

void FNghttp2Connection::Shutdown(uint32 LiveStreamErrorCode)
{
	if (bShutdown)
	{
		return;
	}
	bShutdown = true;

	// Fail live streams, then terminate the session and close the byte-transport. In-flight streams end
	// with LiveStreamErrorCode (Cancelled for a client-side release/Shutdown, Unavailable when the transport
	// thread stops); queued and deferred streams never reached the server, so they end Unavailable
	// (REFUSED_STREAM semantics, retry-safe).
	FailAllStreams(LiveStreamErrorCode, NGHTTP2_REFUSED_STREAM);

	if (Session != nullptr)
	{
		nghttp2_session_terminate_session(Session, NGHTTP2_NO_ERROR);
		PumpSend();
	}

	ByteTransport->Close();
	ClearPumpInterestAndWake();
	SetState(EGrpcConnectivityState::Shutdown);

	PumpHost->RemovePump(PumpHandle);
	PumpHandle.Reset();
}

// ---------------------------------------------------------------------------------------------------
// Pump
// ---------------------------------------------------------------------------------------------------

bool FNghttp2Connection::Tick(float DeltaTime)
{
	LLM_SCOPE_BYTAG(GrpcCore);
	if (bShutdown || bFailed)
	{
		return false;
	}
	if (SessionCallDepth > 0)
	{
		// Nested tick: user code inside a session callback re-pumped the core ticker. The outer pump owns the
		// session; skip this tick (the ticker stays registered).
		return true;
	}
	TGuardValue<bool> InTick(bInTick, true);

	// (1) Advance connect / TLS-ALPN handshake and map the resulting state.
	const FGrpcByteResult TickResult = ByteTransport->Tick();
	const EGrpcByteConnState ByteState = ByteTransport->GetState();
	if (ByteState == EGrpcByteConnState::Connecting || ByteState == EGrpcByteConnState::Handshaking)
	{
		SecondsConnecting += DeltaTime;
		if (SecondsConnecting >= FMath::Max(Policy.MinConnectTimeoutSeconds, Policy.InitialReconnectBackoffSeconds))
		{
			FailConnection(TEXT("connect timed out"), *FString::Printf(TEXT("after %.1fs"), double(SecondsConnecting)));
			return false;
		}
	}
	else if (ByteState == EGrpcByteConnState::Connected)
	{
		SecondsConnecting = 0.0;
	}
	if (ByteState == EGrpcByteConnState::Failed || TickResult.IsError())
	{
		// A failed connect when not established.
		LoseConnection(TEXT("byte transport failed"), *DescribeByteResult(TickResult, TEXT("connect/handshake failed")));
		return false;
	}

	if (ByteState == EGrpcByteConnState::Closed)
	{
		LoseConnection(TEXT("byte transport closed"));
		return false;
	}
	UpdateConnectivityFromByteState(ByteState);

	// (2)/(3) Only pump HTTP/2 once the byte-transport is Connected (ALPN h2 negotiated).
	if (ByteState == EGrpcByteConnState::Connected && Session != nullptr)
	{
		PumpSend();
		if (!bFailed && !bShutdown)
		{
			PumpRecv();
		}
		if (bFailed || bShutdown)
		{
			return false; // failed, or the session / byte transport ended (the pump is already removed)
		}
		FlushDeferredWork();
		if (bSendDeferred)
		{
			PumpSend(); // a send requested from inside a session callback
		}

		// A drained GOAWAY connection (no in-flight streams left) shuts down so the transport reaps it.
		if (bGoawayReceived && StreamMap.Num() == 0 && !bShutdown)
		{
			UE_LOGF(LogGrpcNghttp2, Log, "gRPC connection to %ls drained after GOAWAY; closing", *Authority);
			Shutdown();
		}
		else
		{
			DriveKeepAlive(DeltaTime);
			DriveIdleTimeout(DeltaTime); // may Shutdown() the connection
		}
	}

	// Tell the transport thread what to wait for (an idle open stream only waits for the socket to become
	// readable; the polling fallback keeps the short interval while streams or the handshake are live).
	UpdatePumpInterest();

	// Keep ticking unless we shut down (idle-timeout / GOAWAY drain) this tick, in which case unregister.
	return !bShutdown && !bFailed;
}

void FNghttp2Connection::PumpSend()
{
	// Hold the connection alive for the whole pump: a callback may drop the last external reference.
	TSharedRef<FNghttp2Connection, ESPMode::ThreadSafe> KeepAlive = AsShared();
	if (Session == nullptr)
	{
		return;
	}
	if (SessionCallDepth > 0)
	{
		bSendDeferred = true; // inside a nghttp2 callback: flushed after the session call returns
		return;
	}
	PumpSendNow();
	EndConnectionIfSessionFinished(); // e.g. the GOAWAY nghttp2 queued after a connection error just went out

	// Calls started from callbacks during that pump (user SendMessage/Cancel, keepalive, Shutdown paths
	// that did not come from Tick) must not wait for the next tick.
	if (SessionCallDepth == 0 && !bFailed && (DeferredStreams.Num() > 0 || PendingStreams.Num() > 0))
	{
		FlushDeferredWork();
	}

	// Outside Tick (a command, timer or another connection's callback sent on this connection): the send may
	// have blocked, so refresh the interest now; this pump may already have run in this loop pass.
	if (!bInTick && SessionCallDepth == 0)
	{
		UpdatePumpInterest();
	}
}

void FNghttp2Connection::UpdatePumpInterest()
{
	if (!PumpHandle.IsValid())
	{
		return;
	}
	FGrpcSocketInterest Interest;
	if (!bShutdown && !bFailed)
	{
		Interest = ByteTransport->GetSocketInterest();
		const EGrpcByteConnState ByteState = ByteTransport->GetState();
		if (ByteState == EGrpcByteConnState::Connected && Session != nullptr)
		{
			if (SendPending.Num() > 0)
			{
				if (Interest.Socket != nullptr)
				{
					// The transport decides whether a blocked write needs socket-writable (it does not for TLS
					// WANT_READ: the socket is writable, so asking would return at once until inbound data). A partial
					// write always needs it: the send buffer is full but the transport sees no blocked write.
					Interest.bWantWrite = Interest.bWantWrite || bSendPartial;
				}
				else
				{
					// A socketless transport that blocked: retry shortly (it should Wake when it can take more).
					Interest.WakeAfterSeconds = FGrpcTransportThread::ActiveIntervalSeconds;
				}
			}
			else if (nghttp2_session_want_write(Session))
			{
				Interest.bReadyNow = true; // output nghttp2 can produce now (PumpSend drains it next pass)
			}
		}
		if (bSendDeferred || DeferredStreams.Num() > 0 || bRecvBudgetExhausted)
		{
			Interest.bReadyNow = true; // bRecvBudgetExhausted: inbound bytes left unread by the per-pass read cap
		}
		Interest.bPollingActive = StreamMap.Num() > 0 || bSendDeferred || ByteState != EGrpcByteConnState::Connected;
		const double Deadline = ComputeNextDeadlineSeconds(ByteState);
		if (Deadline >= 0.0)
		{
			Interest.WakeAfterSeconds = Interest.WakeAfterSeconds >= 0.0 ? FMath::Min(Interest.WakeAfterSeconds, Deadline) : Deadline;
		}
	}
	PumpHost->SetPumpInterest(PumpHandle, Interest);
}

double FNghttp2Connection::ComputeNextDeadlineSeconds(EGrpcByteConnState ByteState) const
{
	double Next = -1.0;
	auto Consider = [&Next](double Seconds)
	{
		Seconds = FMath::Max(0.0, Seconds);
		Next = Next < 0.0 ? Seconds : FMath::Min(Next, Seconds);
	};
	if (ByteState == EGrpcByteConnState::Connecting || ByteState == EGrpcByteConnState::Handshaking)
	{
		Consider(FMath::Max(Policy.MinConnectTimeoutSeconds, Policy.InitialReconnectBackoffSeconds) - SecondsConnecting);
	}
	else if (ByteState == EGrpcByteConnState::Connected && Session != nullptr)
	{
		// Mirrors DriveKeepAlive / DriveIdleTimeout.
		if (Policy.KeepAliveIntervalSeconds > 0.0 && (GetLoad() > 0 || Policy.bKeepAliveWithoutCalls))
		{
			if (bKeepAlivePingPending)
			{
				if (Policy.KeepAliveTimeoutSeconds > 0.0)
				{
					Consider(Policy.KeepAliveTimeoutSeconds - SecondsSincePingSent);
				}
			}
			else
			{
				Consider(Policy.KeepAliveIntervalSeconds - SecondsSinceLastRecv);
			}
		}
		if (Policy.IdleTimeoutSeconds > 0.0 && GetLoad() == 0)
		{
			Consider(Policy.IdleTimeoutSeconds - SecondsIdle);
		}
	}
	return Next;
}

void FNghttp2Connection::ClearPumpInterestAndWake()
{
	if (PumpHandle.IsValid())
	{
		PumpHost->SetPumpInterest(PumpHandle, FGrpcSocketInterest());
	}
	PumpHost->Wake();
}

void FNghttp2Connection::PumpSendNow()
{
	bSendDeferred = false;

	// First retry any partial tail buffered from a previous Waiting/partial write.
	while (SendPending.Num() > 0)
	{
		const FGrpcByteResult WriteResult = ByteTransport->Write(MakeArrayView(SendPending.GetData(), SendPending.Num()));
		if (WriteResult.IsOk())
		{
			if (WriteResult.NumBytes >= SendPending.Num())
			{
				SendPending.Reset();
				bSendPartial = false;
			}
			else
			{
				SendPending.RemoveAt(0, WriteResult.NumBytes, EAllowShrinking::No);
				bSendPartial = true;
				return; // still more to flush; retry next tick
			}
		}
		else if (WriteResult.IsWaiting())
		{
			bSendPartial = false;
			return; // would block; retry next tick
		}
		else
		{
			LoseConnection(TEXT("write failed"), *DescribeByteResult(WriteResult, TEXT("closed")));
			return;
		}
	}

	// Then pull fresh outbound chunks from nghttp2.
	for (;;)
	{
		const uint8* Data = nullptr;
		nghttp2_ssize Result;
		{
			checkf(SessionCallDepth == 0, TEXT("nghttp2_session_mem_send2 re-entered from inside a session callback"));
			FSessionCallScope Scope(*this);
			Result = nghttp2_session_mem_send2(Session, &Data);
		}
		if (Result < 0)
		{
			FailConnection(TEXT("nghttp2_session_mem_send2 failed"), ANSI_TO_TCHAR(nghttp2_strerror((int)Result)));
			return;
		}
		if (Result == 0)
		{
			return; // nothing more to send right now
		}

		const FGrpcByteResult WriteResult = ByteTransport->Write(MakeArrayView(Data, (int32)Result));
		if (WriteResult.IsOk())
		{
			if (WriteResult.NumBytes < (int32)Result)
			{
				// Partial write: buffer the unwritten tail for retry next tick.
				SendPending.Append(Data + WriteResult.NumBytes, (int32)Result - WriteResult.NumBytes);
				bSendPartial = true;
				return;
			}
			// fully written; loop for more
		}
		else if (WriteResult.IsWaiting())
		{
			// Would block: buffer the whole chunk for retry next tick.
			SendPending.Append(Data, (int32)Result);
			bSendPartial = false;
			return;
		}
		else
		{
			LoseConnection(TEXT("write failed"), *DescribeByteResult(WriteResult, TEXT("closed")));
			return;
		}
	}
}

void FNghttp2Connection::PumpRecv()
{
	// Hold the connection alive for the whole pump: a callback may drop the last external reference.
	TSharedRef<FNghttp2Connection, ESPMode::ThreadSafe> KeepAlive = AsShared();
	bRecvBudgetExhausted = false;
	if (Session == nullptr)
	{
		return;
	}

	// Bounded per pass (GrpcMaxRecvBytesPerPump): a peer that keeps sending (a fast stream whose window is refilled
	// inline) would otherwise keep this pump running and starve every other pump on the thread. What is left stays
	// in the socket / OpenSSL / transport buffers; bReadyNow brings the loop back after the other pumps.
	int32 BytesThisPass = 0;
	for (;;)
	{
		if (BytesThisPass >= GrpcMaxRecvBytesPerPump)
		{
			bRecvBudgetExhausted = true;
			return;
		}
		const FGrpcByteResult ReadResult = ByteTransport->Read(MakeArrayView(RecvBuffer, (int32)sizeof(RecvBuffer)));
		if (ReadResult.IsOk())
		{
			BytesThisPass += ReadResult.NumBytes;
			nghttp2_ssize Consumed;
			{
				checkf(SessionCallDepth == 0, TEXT("nghttp2_session_mem_recv2 re-entered from inside a session callback"));
				FSessionCallScope Scope(*this);
				Consumed = nghttp2_session_mem_recv2(Session, RecvBuffer, (size_t)ReadResult.NumBytes);
			}
			if (Consumed < 0)
			{
				FailConnection(TEXT("nghttp2_session_mem_recv2 failed"), ANSI_TO_TCHAR(nghttp2_strerror((int)Consumed)));
				return;
			}
			// Calls started from callbacks were deferred; admit them now rather than next tick.
			FlushDeferredWork();
			// Receiving may have produced WINDOW_UPDATE / SETTINGS ACK (or callback-submitted streams) to send.
			if (bSendDeferred || nghttp2_session_want_write(Session))
			{
				PumpSend();
			}
			// A connection error (or a GOAWAY with nothing left in flight) ends the session with Consumed >= 0.
			EndConnectionIfSessionFinished();
			if (bFailed || bShutdown)
			{
				return;
			}
			// Loop to drain any further buffered inbound bytes.
		}
		else if (ReadResult.IsWaiting())
		{
			return; // no more data this tick
		}
		else
		{
			LoseConnection(TEXT("read ended"), *DescribeByteResult(ReadResult, TEXT("closed by peer")));
			return;
		}
	}
}

// ---------------------------------------------------------------------------------------------------
// Connectivity state mapping
// ---------------------------------------------------------------------------------------------------

void FNghttp2Connection::UpdateConnectivityFromByteState(EGrpcByteConnState ByteState)
{
	if (bShutdown || bFailed)
	{
		return;
	}

	EGrpcConnectivityState Mapped = State;
	switch (ByteState)
	{
	case EGrpcByteConnState::Idle:        Mapped = EGrpcConnectivityState::Idle;             break;
	case EGrpcByteConnState::Connecting:  Mapped = EGrpcConnectivityState::Connecting;       break;
	case EGrpcByteConnState::Handshaking: Mapped = EGrpcConnectivityState::Connecting;       break;
	case EGrpcByteConnState::Connected:   Mapped = EGrpcConnectivityState::Ready;            break;
	case EGrpcByteConnState::Failed:      Mapped = EGrpcConnectivityState::TransientFailure; break;
	case EGrpcByteConnState::Closed:      Mapped = EGrpcConnectivityState::Shutdown;         break;
	default: break;
	}
	SetState(Mapped);
}

void FNghttp2Connection::SetState(EGrpcConnectivityState NewState)
{
	if (State == NewState)
	{
		return;
	}
	if (NewState == EGrpcConnectivityState::Ready)
	{
		UE_LOGF(LogGrpcNghttp2, Log, "gRPC connection to %ls ready (was %ls)", *Authority, LexToString(State));
		FailedAttemptsBefore = 0; // a later failure of this connection opens a new failure streak
	}
	State = NewState;
	if (OnStateChanged)
	{
		OnStateChanged(NewState);
	}
}

// ---------------------------------------------------------------------------------------------------
// Stream management
// ---------------------------------------------------------------------------------------------------

TSharedRef<FNghttp2Stream> FNghttp2Connection::StartStream(const FString& Path, const FGrpcMetadata& RequestHeaders)
{
	LLM_SCOPE_BYTAG(GrpcCore);
	TSharedRef<FNghttp2Stream> Stream = MakeShared<FNghttp2Stream>(RequestHeaders);

	if (Session == nullptr || !IsAcceptingNewStreams())
	{
		// Session unavailable: bind an invalid id (so Cancel() etc. are safe no-ops) and deliver a
		// terminal Unavailable on the next tick so the call layer's future resolves instead of hanging.
		Stream->Bind(AsShared(), -1);
		DeliverOrphanClose(Stream);
		return Stream;
	}

	Stream->Bind(AsShared(), -1);
	if (SessionCallDepth > 0)
	{
		// Inside a nghttp2 callback: must not touch the session. Not subject to the queue cap; the normal
		// submit / queue / reject decision runs in FlushDeferredWork once the session call returns.
		DeferredStreams.Add(FPendingStream{Path, Stream});
		return Stream;
	}

	AdmitStream(Path, Stream);
	return Stream;
}

void FNghttp2Connection::AdmitStream(const FString& Path, const TSharedRef<FNghttp2Stream>& Stream)
{
	if (Session == nullptr || !IsAcceptingNewStreams())
	{
		DeliverOrphanClose(Stream);
		return;
	}
	if (!HasSubmitSlot() || PendingStreams.Num() > 0)
	{
		if (HasQueueCapacity())
		{
			PendingStreams.Add(FPendingStream{Path, Stream});
		}
		else
		{
			DeliverOrphanClose(Stream);
		}
		return;
	}

	SubmitStream(Path, Stream);
}

void FNghttp2Connection::FlushDeferredWork()
{
	if (SessionCallDepth > 0 || bFlushingDeferred)
	{
		return;
	}
	TGuardValue<bool> Guard(bFlushingDeferred, true);
	TSharedRef<FNghttp2Connection, ESPMode::ThreadSafe> KeepAlive = AsShared();
	// Submitting can run callbacks that start more calls, so loop until nothing is deferred.
	while (!bFailed && !bShutdown && (DeferredStreams.Num() > 0 || PendingStreams.Num() > 0))
	{
		if (DeferredStreams.Num() > 0)
		{
			// Queued streams are older than deferred ones: give them any freed slots first (FIFO), so the
			// admit below does not see "slot free but queue non-empty" with a full queue and reject.
			ActivatePendingStreams();
			TArray<FPendingStream> Batch = MoveTemp(DeferredStreams);
			DeferredStreams.Reset();
			for (const FPendingStream& Entry : Batch)
			{
				if (Entry.Stream->IsOpen())
				{
					AdmitStream(Entry.Path, Entry.Stream);
				}
			}
			continue;
		}
		const int32 Before = PendingStreams.Num();
		ActivatePendingStreams();
		if (PendingStreams.Num() == Before && DeferredStreams.Num() == 0)
		{
			break; // no slot free: queued streams wait for a stream to close
		}
	}
}

void FNghttp2Connection::SubmitStream(const FString& Path, const TSharedRef<FNghttp2Stream>& Stream)
{
	const FGrpcMetadata& RequestHeaders = Stream->GetRequestHeaders();
	// Build the nghttp2_nv array: pseudo-headers FIRST, then every request header. COPY names/values
	// (NGHTTP2_NV_FLAG_NONE) — our UTF-8 temporaries are short-lived, so copying is the safe, correct
	// choice. We stage each name/value as UTF-8 in a stable TArray<uint8> (FTCHARToUTF8 is non-movable so
	// it cannot live in a TArray; submit_request2 reads these buffers synchronously then copies them).
	TArray<TArray<uint8>> Utf8Storage;
	Utf8Storage.Reserve(8 + RequestHeaders.Entries.Num() * 2);

	auto MakeNv = [&Utf8Storage](const ANSICHAR* LiteralName, int32 NameLen, const FString& Value) -> nghttp2_nv
	{
		const FTCHARToUTF8 Conv(*Value);
		TArray<uint8>& Buf = Utf8Storage.Emplace_GetRef();
		Buf.Append((const uint8*)Conv.Get(), Conv.Length());
		nghttp2_nv Nv;
		Nv.name = (uint8_t*)LiteralName;
		Nv.value = Buf.GetData();
		Nv.namelen = (size_t)NameLen;
		Nv.valuelen = (size_t)Buf.Num();
		Nv.flags = NGHTTP2_NV_FLAG_NONE;
		return Nv;
	};

	auto MakeNvPair = [&Utf8Storage](const FString& Name, const FString& Value) -> nghttp2_nv
	{
		const FTCHARToUTF8 NameConv(*Name);
		TArray<uint8>& NameBuf = Utf8Storage.Emplace_GetRef();
		NameBuf.Append((const uint8*)NameConv.Get(), NameConv.Length());

		const FTCHARToUTF8 ValueConv(*Value);
		TArray<uint8>& ValueBuf = Utf8Storage.Emplace_GetRef();
		ValueBuf.Append((const uint8*)ValueConv.Get(), ValueConv.Length());

		nghttp2_nv Nv;
		Nv.name = NameBuf.GetData();
		Nv.value = ValueBuf.GetData();
		Nv.namelen = (size_t)NameBuf.Num();
		Nv.valuelen = (size_t)ValueBuf.Num();
		Nv.flags = NGHTTP2_NV_FLAG_NONE;
		return Nv;
	};

	TArray<nghttp2_nv> Nvs;
	Nvs.Reserve(4 + RequestHeaders.Entries.Num());
	// :method is a constant; the rest are dynamic values staged as UTF-8.
	{
		nghttp2_nv MethodNv;
		MethodNv.name = (uint8_t*)":method";
		MethodNv.value = (uint8_t*)"POST";
		MethodNv.namelen = 7;
		MethodNv.valuelen = 4;
		MethodNv.flags = NGHTTP2_NV_FLAG_NONE;
		Nvs.Add(MethodNv);
	}
	Nvs.Add(MakeNv(":scheme", 7, Scheme));
	Nvs.Add(MakeNv(":authority", 10, Authority));
	Nvs.Add(MakeNv(":path", 5, Path));

	for (const TPair<FString, FString>& Pair : RequestHeaders.Entries)
	{
		Nvs.Add(MakeNvPair(Pair.Key, Pair.Value));
	}

	nghttp2_data_provider2 Provider;
	Provider.source.ptr = &Stream.Get();
	Provider.read_callback = &FNghttp2Stream::DataProviderRead;

	checkf(SessionCallDepth == 0, TEXT("nghttp2_submit_request2 called from inside a session callback"));
	const int32 StreamId = nghttp2_submit_request2(
		Session, /*pri_spec*/ nullptr, Nvs.GetData(), (size_t)Nvs.Num(), &Provider, &Stream.Get());

	if (StreamId < 0)
	{
		UE_LOGF(LogGrpcNghttp2, Error, "nghttp2_submit_request2 failed for %ls: %ls",
			*Path, ANSI_TO_TCHAR(nghttp2_strerror(StreamId)));
		DeliverOrphanClose(Stream);
		return;
	}

	Stream->Bind(AsShared(), StreamId);
	StreamMap.Add(StreamId, Stream);

	// Flush the new request bytes if the connection is already Ready.
	if (State == EGrpcConnectivityState::Ready)
	{
		PumpSend();
	}
}

void FNghttp2Connection::ActivatePendingStreams()
{
	while (IsAcceptingNewStreams() && PendingStreams.Num() > 0 && HasSubmitSlot())
	{
		FPendingStream Pending = MoveTemp(PendingStreams[0]);
		PendingStreams.RemoveAt(0);
		if (Pending.Stream->IsOpen())
		{
			SubmitStream(Pending.Path, Pending.Stream);
		}
	}
}

void FNghttp2Connection::CancelPendingStream(FNghttp2Stream* Stream)
{
	const int32 Index = PendingStreams.IndexOfByPredicate([Stream](const FPendingStream& Pending)
	{
		return &Pending.Stream.Get() == Stream;
	});
	if (Index != INDEX_NONE)
	{
		TSharedRef<FNghttp2Stream> Held = PendingStreams[Index].Stream;
		PendingStreams.RemoveAt(Index);
		Held->OnStreamClosed(NGHTTP2_CANCEL);
	}
	else if (Stream != nullptr && Stream->IsOpen())
	{
		// Rejected streams are not in the queue, but can still be cancelled before orphan close.
		Stream->OnStreamClosed(NGHTTP2_CANCEL);
	}
}

void FNghttp2Connection::ResumeStreamData(int32 StreamId)
{
	if (Session == nullptr || StreamId < 0)
	{
		return;
	}
	nghttp2_session_resume_data(Session, StreamId);
	if (State == EGrpcConnectivityState::Ready)
	{
		PumpSend();
	}
}

void FNghttp2Connection::ConsumeReceivedBytes(int32 StreamId, int32 NumBytes)
{
	if (Session == nullptr || bShutdown || bFailed || !bManualWindowUpdate || StreamId <= 0 || NumBytes <= 0)
	{
		return;
	}
	// Also valid after the stream closed: nghttp2 then only credits the connection window.
	nghttp2_session_consume(Session, StreamId, (size_t)NumBytes);
	if (State == EGrpcConnectivityState::Ready)
	{
		PumpSend(); // flush the WINDOW_UPDATE (deferred when inside a session call)
	}
}

void FNghttp2Connection::ResetStream(int32 StreamId, uint32 ErrorCode)
{
	if (Session == nullptr || StreamId < 0)
	{
		return;
	}
	nghttp2_submit_rst_stream(Session, NGHTTP2_FLAG_NONE, StreamId, ErrorCode);
	if (State == EGrpcConnectivityState::Ready)
	{
		PumpSend();
	}
}

void FNghttp2Connection::FailAllStreams(uint32 Http2ErrorCode, uint32 UnsentErrorCode)
{
	// Snapshot: OnStreamClosed may re-enter via the call layer, and RemoveStream mutates the map.
	TArray<TSharedRef<FNghttp2Stream>> Streams;
	TArray<TSharedRef<FNghttp2Stream>> Unsent; // queued / deferred: never submitted to the session
	Streams.Reserve(StreamMap.Num());
	for (const TPair<int32, TSharedRef<FNghttp2Stream>>& Pair : StreamMap)
	{
		Streams.Add(Pair.Value);
	}
	StreamMap.Reset();
	for (const FPendingStream& Pending : PendingStreams)
	{
		Unsent.Add(Pending.Stream);
	}
	PendingStreams.Reset();
	for (const FPendingStream& Deferred : DeferredStreams)
	{
		Unsent.Add(Deferred.Stream);
	}
	DeferredStreams.Reset();

	for (const TSharedRef<FNghttp2Stream>& Stream : Streams)
	{
		Stream->OnStreamClosed(Http2ErrorCode);
	}
	for (const TSharedRef<FNghttp2Stream>& Stream : Unsent)
	{
		Stream->OnStreamClosed(UnsentErrorCode);
	}
}

void FNghttp2Connection::FailConnection(const TCHAR* Reason, const TCHAR* Detail)
{
	if (bShutdown || bFailed)
	{
		return;
	}
	// One Warning per failure streak (the first failed attempt); later consecutive attempts log at Log. The
	// connection resets the streak when it reaches Ready, so a failure after Ready logs a Warning again.
	if (FailedAttemptsBefore == 0)
	{
		UE_LOGF(LogGrpcNghttp2, Warning, "gRPC connection to %ls failed in state %ls: %ls%ls%ls; retrying after backoff",
			*Authority, LexToString(State), Reason, Detail != nullptr ? TEXT(": ") : TEXT(""), Detail != nullptr ? Detail : TEXT(""));
	}
	else
	{
		UE_LOGF(LogGrpcNghttp2, Log, "gRPC connection to %ls failed again (attempt %d of this failure streak) in state %ls: %ls%ls%ls; retrying after backoff",
			*Authority, FailedAttemptsBefore + 1, LexToString(State), Reason, Detail != nullptr ? TEXT(": ") : TEXT(""), Detail != nullptr ? Detail : TEXT(""));
	}
	bFailed = true;
	ByteTransport->Close();
	ClearPumpInterestAndWake(); // the socket is gone; the transport pump reacts in the next pass
	FailAllStreams(NGHTTP2_REFUSED_STREAM, NGHTTP2_REFUSED_STREAM);
	SetState(EGrpcConnectivityState::TransientFailure);
}

void FNghttp2Connection::LoseConnection(const TCHAR* Reason, const TCHAR* Detail, uint32 LiveStreamErrorCode)
{
	if (bShutdown || bFailed)
	{
		return;
	}
	if (!bEstablished && !bGoawayReceived)
	{
		FailConnection(Reason, Detail); // never got an HTTP/2 answer: a failed connect, retried after backoff
		return;
	}
	UE_LOGF(LogGrpcNghttp2, Log, "gRPC connection to %ls ended in state %ls: %ls%ls%ls",
		*Authority, LexToString(State), Reason, Detail != nullptr ? TEXT(": ") : TEXT(""), Detail != nullptr ? Detail : TEXT(""));
	// Terminal, not failed: the transport reaps it and connects again on the next call (no backoff).
	bShutdown = true;
	ByteTransport->Close();
	ClearPumpInterestAndWake();
	FailAllStreams(LiveStreamErrorCode, NGHTTP2_REFUSED_STREAM);
	SetState(EGrpcConnectivityState::Shutdown);
	PumpHost->RemovePump(PumpHandle);
	PumpHandle.Reset();
}

bool FNghttp2Connection::EndConnectionIfSessionFinished()
{
	if (Session == nullptr || bShutdown || bFailed || SessionCallDepth > 0 ||
		nghttp2_session_want_read(Session) != 0 || nghttp2_session_want_write(Session) != 0)
	{
		return false;
	}
	if (bGoawayReceived && GetLoad() == 0)
	{
		UE_LOGF(LogGrpcNghttp2, Log, "gRPC connection to %ls drained after GOAWAY; closing", *Authority);
		Shutdown();
	}
	else
	{
		// nghttp2 hit a connection error (it sent GOAWAY and stopped processing), or the GOAWAY exchange ended with
		// streams still open. Those streams can no longer progress: close them now. After a received GOAWAY that is a
		// connection loss (REFUSED_STREAM: Unavailable). A connection error is a peer protocol violation: PROTOCOL_ERROR,
		// which maps to Internal per gRPC PROTOCOL-HTTP2.md (retrying against the same peer would not help).
		UE_LOGF(LogGrpcNghttp2, Warning, "nghttp2 session terminated (%ls) with %d stream(s) in flight; ending the connection",
			bGoawayReceived ? TEXT("GOAWAY received") : TEXT("connection error"), StreamMap.Num());
		LoseConnection(TEXT("session terminated"), bGoawayReceived ? TEXT("GOAWAY received") : TEXT("connection error"),
			bGoawayReceived ? NGHTTP2_REFUSED_STREAM : NGHTTP2_PROTOCOL_ERROR);
	}
	return true;
}

TSharedPtr<FNghttp2Stream> FNghttp2Connection::GetStream(int32 StreamId) const
{
	if (const TSharedRef<FNghttp2Stream>* Found = StreamMap.Find(StreamId))
	{
		return *Found;
	}
	return nullptr;
}

void FNghttp2Connection::RemoveStream(int32 StreamId)
{
	StreamMap.Remove(StreamId);
}

void FNghttp2Connection::DeliverOrphanClose(const TSharedRef<FNghttp2Stream>& Stream)
{
	// One-shot on the pump host (not this connection's pump, which may be unregistered when
	// bShutdown). REFUSED_STREAM maps to EGrpcStatus::Unavailable: the RPC never reached the server.
	// The captured TSharedRef keeps the stream alive until it fires.
	TUniqueFunction<void()> Task = [Stream]()
	{
		Stream->OnStreamClosed(NGHTTP2_REFUSED_STREAM);
	};
	if (!PumpHost->TryPost(Task))
	{
		// The transport thread stopped (this runs on it, during its final drain or a stop hook): nothing will
		// run the task, so close now. Callers handle a stream that closed inside StartStream (the proxy checks
		// IsOpen() after the start); a stream with bound delegates simply closes Unavailable here.
		Stream->OnStreamClosed(NGHTTP2_REFUSED_STREAM);
	}
}

void FNghttp2Connection::NotifyInboundFrame(bool bWasPingAck)
{
	// Any inbound frame proves the peer is alive: reset the keepalive idle timer.
	SecondsSinceLastRecv = 0.0;
	if (bWasPingAck)
	{
		bKeepAlivePingPending = false;
	}
}

void FNghttp2Connection::DriveKeepAlive(double DeltaTime)
{
	if (Policy.KeepAliveIntervalSeconds <= 0.0 || Session == nullptr)
	{
		return; // keepalive disabled
	}

	// Without an active RPC, only ping if the policy permits it; otherwise hold the timer at zero so a
	// later RPC gets a full interval before the first ping.
	if (GetLoad() == 0 && !Policy.bKeepAliveWithoutCalls)
	{
		SecondsSinceLastRecv = 0.0;
		return;
	}

	if (bKeepAlivePingPending)
	{
		// Awaiting a PONG: fail the connection if it does not arrive within the timeout.
		SecondsSincePingSent += DeltaTime;
		if (Policy.KeepAliveTimeoutSeconds > 0.0 && SecondsSincePingSent >= Policy.KeepAliveTimeoutSeconds)
		{
			FailConnection(TEXT("keepalive PING unacknowledged"),
				*FString::Printf(TEXT("after %.1fs"), double(Policy.KeepAliveTimeoutSeconds)));
		}
		return;
	}

	SecondsSinceLastRecv += DeltaTime;
	if (SecondsSinceLastRecv >= Policy.KeepAliveIntervalSeconds)
	{
		// Send an HTTP/2 PING; the peer echoes it back as a PING+ACK (nghttp2 auto-acks by default).
		uint8 OpaqueData[8];
		++PingSequence;
		FMemory::Memcpy(OpaqueData, &PingSequence, sizeof(OpaqueData));
		const int PingResult = nghttp2_submit_ping(Session, NGHTTP2_FLAG_NONE, OpaqueData);
		if (PingResult != 0)
		{
			FailConnection(TEXT("keepalive PING submit failed"), ANSI_TO_TCHAR(nghttp2_strerror(PingResult)));
			return;
		}
		FMemory::Memcpy(PendingPingData, OpaqueData, sizeof(OpaqueData));
		bKeepAlivePingPending = true;
		SecondsSincePingSent = 0.0;
		PumpSend();
	}
}

void FNghttp2Connection::DriveIdleTimeout(double DeltaTime)
{
	if (Policy.IdleTimeoutSeconds <= 0.0 || bShutdown)
	{
		return; // disabled (or already shutting down)
	}

	if (GetLoad() > 0)
	{
		SecondsIdle = 0.0; // active RPC(s): not idle
		return;
	}

	SecondsIdle += DeltaTime;
	if (SecondsIdle >= Policy.IdleTimeoutSeconds)
	{
		// No active streams for the idle period: close the connection. The transport reaps the terminal
		// connection and lazily creates a fresh one for the next RPC.
		UE_LOGF(LogGrpcNghttp2, Log, "gRPC connection to %ls idle for %.1fs; closing", *Authority, Policy.IdleTimeoutSeconds);
		Shutdown();
	}
}

int32 FNghttp2Connection::GetEffectiveMaxConcurrentStreams() const
{
	int32 Limit = (Policy.MaxConcurrentStreamsPerConnection > 0) ? Policy.MaxConcurrentStreamsPerConnection : MAX_int32;

	if (Session != nullptr)
	{
		// The peer's advertised cap (defaults very high until its SETTINGS arrive). Clamp to it.
		const uint32 Remote = nghttp2_session_get_remote_settings(Session, NGHTTP2_SETTINGS_MAX_CONCURRENT_STREAMS);
		if ((int64)Remote < (int64)Limit)
		{
			Limit = (int32)Remote;
		}
	}
	return Limit;
}

FNghttp2Stream* FNghttp2Connection::ResolveStream(nghttp2_session* /*InSession*/, int32 StreamId) const
{
	// StreamMap is AUTHORITATIVE: it holds the TSharedRef that keeps the stream alive. We must NOT
	// fall back to nghttp2_session_get_stream_user_data() — after FailAllStreams()/RemoveStream() drops
	// a stream from the map, the call layer can release its TSharedPtr and destroy the FNghttp2Stream
	// while the session still holds a now-dangling raw pointer in stream_user_data and may deliver a
	// late callback (e.g. during terminate_session()+PumpSend() in Shutdown()). Resolving only via the
	// map guarantees a removed stream resolves to null instead of freed memory.
	if (const TSharedRef<FNghttp2Stream>* Found = StreamMap.Find(StreamId))
	{
		return &Found->Get();
	}
	return nullptr;
}

// ---------------------------------------------------------------------------------------------------
// nghttp2 callbacks (user_data == FNghttp2Connection*)
// ---------------------------------------------------------------------------------------------------

int FNghttp2Connection::OnBeginHeaders(nghttp2_session* /*Session*/, const nghttp2_frame* Frame, void* UserData)
{
	// The per-stream sink is the FNghttp2Stream itself (resolved lazily in OnHeaderCallback). A new header block
	// (initial headers or trailers) starts its own received header list budget.
	FNghttp2Connection* Self = static_cast<FNghttp2Connection*>(UserData);
	if (Self != nullptr && Frame != nullptr && Frame->hd.type == NGHTTP2_HEADERS)
	{
		if (TSharedPtr<FNghttp2Stream> Stream = Self->GetStream(Frame->hd.stream_id))
		{
			Stream->OnBeginHeaderBlock();
		}
	}
	return 0;
}

int FNghttp2Connection::OnHeaderCallback(nghttp2_session* InSession, const nghttp2_frame* Frame,
	nghttp2_rcbuf* Name, nghttp2_rcbuf* Value, uint8_t /*Flags*/, void* UserData)
{
	FNghttp2Connection* Self = static_cast<FNghttp2Connection*>(UserData);
	if (Self == nullptr || Frame == nullptr)
	{
		return 0;
	}

	// Pin: a user delegate may release the channel and drop the map's reference mid-callback.
	TSharedPtr<FNghttp2Stream> Stream = Self->GetStream(Frame->hd.stream_id);
	if (!Stream.IsValid())
	{
		return 0; // unknown stream (e.g. already closed) — ignore
	}

	const nghttp2_vec NameVec = nghttp2_rcbuf_get_buf(Name);
	const nghttp2_vec ValueVec = nghttp2_rcbuf_get_buf(Value);

	// Received header list limit (checked before anything is copied): over it, nghttp2 resets the stream
	// (RST_STREAM INTERNAL_ERROR), ignores the rest of the block, and the close reports RESOURCE_EXHAUSTED.
	if (!Stream->AccountInboundHeader(NameVec.len, ValueVec.len))
	{
		UE_LOGF(LogGrpcNghttp2, Warning, "nghttp2 stream %d: received header list exceeds %d bytes or %d fields; resetting the stream",
			Frame->hd.stream_id, (int32)GrpcMaxHeaderListSize, (int32)GrpcMaxHeaderListEntries);
		return NGHTTP2_ERR_TEMPORAL_CALLBACK_FAILURE;
	}

	const FString NameStr = FString(FUTF8ToTCHAR((const ANSICHAR*)NameVec.base, (int32)NameVec.len));
	const FString ValueStr = FString(FUTF8ToTCHAR((const ANSICHAR*)ValueVec.base, (int32)ValueVec.len));

	Stream->OnInboundHeader(NameStr, ValueStr);
	return 0;
}

int FNghttp2Connection::OnFrameRecv(nghttp2_session* InSession, const nghttp2_frame* Frame, void* UserData)
{
	FNghttp2Connection* Self = static_cast<FNghttp2Connection*>(UserData);
	if (Self == nullptr || Frame == nullptr)
	{
		return 0;
	}

	// Record inbound liveness for keepalive; a PING with the ACK flag is the PONG for our keepalive PING.
	const bool bPingAck = Self->bKeepAlivePingPending && Frame->hd.type == NGHTTP2_PING &&
		((Frame->hd.flags & NGHTTP2_FLAG_ACK) != 0) &&
		FMemory::Memcmp(Frame->ping.opaque_data, Self->PendingPingData, sizeof(Self->PendingPingData)) == 0;
	Self->NotifyInboundFrame(bPingAck);
	if (Frame->hd.type == NGHTTP2_SETTINGS && (Frame->hd.flags & NGHTTP2_FLAG_ACK) == 0)
	{
		Self->bEstablished = true; // the peer speaks HTTP/2: a later transport loss is not a failed connect
	}

	// GOAWAY: the peer is draining. Stop accepting new streams here (the transport routes new RPCs to a
	// fresh connection); in-flight streams complete, then Tick() shuts the connection down once empty.
	if (Frame->hd.type == NGHTTP2_GOAWAY)
	{
		Self->bGoawayReceived = true;
		Self->LastGoawayStreamId = FMath::Min(Self->LastGoawayStreamId, Frame->goaway.last_stream_id);
		// grpc-core: a server that thinks we ping too often sends GOAWAY(ENHANCE_YOUR_CALM, "too_many_pings").
		// The transport doubles the keepalive interval for its next connections.
		static constexpr ANSICHAR TooManyPings[] = "too_many_pings";
		const size_t TooManyPingsLen = UE_ARRAY_COUNT(TooManyPings) - 1;
		if (Frame->goaway.error_code == NGHTTP2_ENHANCE_YOUR_CALM && Frame->goaway.opaque_data_len == TooManyPingsLen &&
			Frame->goaway.opaque_data != nullptr && FMemory::Memcmp(Frame->goaway.opaque_data, TooManyPings, TooManyPingsLen) == 0 &&
			Self->OnTooManyPings)
		{
			Self->OnTooManyPings();
		}
		TArray<FPendingStream> Pending = MoveTemp(Self->PendingStreams);
		Self->PendingStreams.Reset();
		for (const FPendingStream& Entry : Pending)
		{
			Entry.Stream->OnStreamClosed(NGHTTP2_REFUSED_STREAM);
		}
	}

	// Fire OnHeadersComplete when a HEADERS block ends. initial-vs-trailers is finalized inside the
	// stream (it tracks whether DATA / a prior header block was seen).
	if (Frame->hd.type == NGHTTP2_HEADERS && (Frame->hd.flags & NGHTTP2_FLAG_END_HEADERS))
	{
		if (TSharedPtr<FNghttp2Stream> Stream = Self->GetStream(Frame->hd.stream_id))
		{
			Stream->OnHeadersComplete();
			if ((Frame->hd.flags & NGHTTP2_FLAG_END_STREAM) != 0)
			{
				// The server ended the response (trailers, Trailers-Only or a non-gRPC answer). nghttp2 closes the
				// stream only once both sides ended, and the data provider defers until WritesDone, so a bidi call the
				// server finished without RST_STREAM would stay open. As grpc-core does: complete the call now with the
				// received status and reset our still-open side with RST_STREAM(NO_ERROR). The close that follows the
				// reset is ignored by the stream (already closed).
				Stream->OnRemoteEndStream();
				const int32 StreamId = Frame->hd.stream_id;
				if (Stream->IsOpen() && nghttp2_session_get_stream_local_close(InSession, StreamId) == 0)
				{
					Self->ResetStream(StreamId, NGHTTP2_NO_ERROR); // queued; sent after this session call returns
					Stream->OnStreamClosed(NGHTTP2_NO_ERROR);
				}
			}
		}
	}
	return 0;
}

int FNghttp2Connection::OnDataChunkRecv(nghttp2_session* InSession, uint8_t /*Flags*/, int32_t StreamId,
	const uint8_t* Data, size_t Len, void* UserData)
{
	FNghttp2Connection* Self = static_cast<FNghttp2Connection*>(UserData);
	if (Self == nullptr)
	{
		return 0;
	}
	// Manual flow control: the chunk is acknowledged now, unless the stream's receiver took it over (it posted the
	// chunk to another thread and acknowledges it through ConsumeReceivedBytes once delivered). A chunk for a stream
	// we no longer track is acknowledged at once so the connection window never leaks.
	bool bConsumeDeferred = false;
	if (TSharedPtr<FNghttp2Stream> Stream = Self->GetStream(StreamId))
	{
		bConsumeDeferred = Stream->OnDataChunk(MakeArrayView(Data, (int32)Len));
	}
	if (!bConsumeDeferred && Self->bManualWindowUpdate && Len > 0)
	{
		nghttp2_session_consume(InSession, StreamId, Len); // queues WINDOW_UPDATE; PumpRecv flushes it
	}
	return 0;
}

int FNghttp2Connection::OnStreamClose(nghttp2_session* InSession, int32_t StreamId, uint32_t ErrorCode, void* UserData)
{
	FNghttp2Connection* Self = static_cast<FNghttp2Connection*>(UserData);
	if (Self == nullptr)
	{
		return 0;
	}

	// Keep the stream alive across the close callback so the data-provider source.ptr stays valid; only
	// remove from the map AFTER firing OnStreamClosed.
	TSharedPtr<FNghttp2Stream> Stream = Self->GetStream(StreamId);
	if (Stream.IsValid())
	{
		Stream->OnStreamClosed(StreamId > Self->LastGoawayStreamId ? NGHTTP2_REFUSED_STREAM : ErrorCode);
		Self->RemoveStream(StreamId);
	}
	return 0;
}

} // namespace UE::Grpc::Nghttp2
