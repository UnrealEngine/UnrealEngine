// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "GrpcCore/IGrpcTransport.h"
#include "ByteTransport/IGrpcByteTransport.h"
#include "Nghttp2/Nghttp2Common.h"
#include "Threading/GrpcPumpHost.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"

namespace UE::Grpc::Nghttp2
{

class FNghttp2Stream;

// ---------------------------------------------------------------------------------------------------
// FNghttp2Connection — owns the nghttp2 client session and ONE reused HTTP/2 connection per authority.
//
// It drives the byte-transport seam on a single pump delegate (pump host: game-thread ticker or transport thread). Each tick it:
//   (1) calls ByteTransport->Tick() and maps EGrpcByteConnState -> EGrpcConnectivityState, bubbling
//       any change up to the owning transport (which broadcasts OnConnectivityStateChanged);
//   (2) once Connected, drains nghttp2 outbound via PumpSend (mem_send2 -> ByteTransport->Write,
//       buffering any partial/Waiting tail in SendPending for retry next tick);
//   (3) reads inbound via ByteTransport->Read into RecvBuffer and feeds nghttp2_session_mem_recv2.
//
// Streams are multiplexed over one connection; the owning transport manages pool growth and retries.
// ---------------------------------------------------------------------------------------------------
class FNghttp2Connection : public TSharedFromThis<FNghttp2Connection, ESPMode::ThreadSafe>
{
public:
	// Called by the connection when its mapped connectivity state changes, so the owning transport can
	// broadcast OnConnectivityStateChanged.
	using FOnStateChanged = TFunction<void(EGrpcConnectivityState /*NewState*/)>;

	// Called on the owning thread (from inside the session callback that received the frame) when the peer sends
	// GOAWAY(ENHANCE_YOUR_CALM, debug data "too_many_pings"), so the owning transport can back off the keepalive
	// interval for its later connections (grpc-core behavior). Must not call back into this connection.
	using FOnTooManyPings = TFunction<void()>;

	// Creates a connection, builds the client session, submits SETTINGS, begins the async connect and
	// registers its pump on InPumpHost. The connection is held alive by the returned TSharedRef (the
	// transport) plus the pump's TWeakPtr.
	static TSharedRef<FNghttp2Connection, ESPMode::ThreadSafe> Create(
		const TSharedRef<IGrpcByteTransport, ESPMode::ThreadSafe>& InByteTransport,
		const FString& InHost, uint16 InPort, const FString& InAuthority, const FString& InScheme,
		const FGrpcConnectionPolicy& InPolicy, FOnStateChanged InOnStateChanged, TSharedRef<IGrpcPumpHost> InPumpHost,
		FOnTooManyPings InOnTooManyPings = FOnTooManyPings(), int32 InFailedAttemptsBefore = 0);

	~FNghttp2Connection();

	// Opens a new HTTP/2 stream (submit_request2 with pseudo + request headers + outbound data provider)
	// multiplexed over this connection. Non-blocking: if the session is not yet Ready the stream is
	// still submitted and its bytes flush once Connected.
	TSharedRef<FNghttp2Stream> StartStream(const FString& Path, const FGrpcMetadata& RequestHeaders);

	EGrpcConnectivityState GetConnectivityState() const { return State; }

	// True once the connection has terminally shut down (e.g. idle-timeout close, or an established connection
	// that lost its byte transport or whose session ended, see LoseConnection). The transport prunes such
	// connections and creates a fresh one for the next RPC, with no reconnect backoff.
	bool IsTerminal() const { return State == EGrpcConnectivityState::Shutdown; }

	// Whether new streams may be multiplexed here: live AND not draining after a received GOAWAY.
	bool IsAcceptingNewStreams() const { return !bShutdown && !bFailed && !bGoawayReceived; }
	bool IsFailed() const { return bFailed; }
	bool HasQueueCapacity() const { return PendingStreams.Num() < FMath::Max(0, Policy.MaxPendingStreamsPerConnection); }

	// Number of streams currently in flight on this connection.
	int32 GetActiveStreamCount() const { return StreamMap.Num(); }

	// Streams this connection is responsible for: in flight + queued + started from inside a session
	// callback and not yet admitted. The transport routes (and grows the pool) on this number.
	int32 GetLoad() const { return StreamMap.Num() + PendingStreams.Num() + DeferredStreams.Num(); }

	// Effective concurrent-stream cap = min(policy, peer SETTINGS_MAX_CONCURRENT_STREAMS). Used by the
	// transport to decide when to grow the subchannel pool.
	int32 GetEffectiveMaxConcurrentStreams() const;
	bool HasCapacity() const { return GetLoad() < GetEffectiveMaxConcurrentStreams(); }

	// Begins graceful shutdown: terminates the session, fails live streams, closes the byte-transport,
	// and unregisters the pump. In-flight streams close with LiveStreamErrorCode (NGHTTP2_CANCEL ->
	// Cancelled for a client-side release; the transport-thread stop passes NGHTTP2_REFUSED_STREAM ->
	// Unavailable); queued and deferred streams always close Unavailable.
	void Shutdown(uint32 LiveStreamErrorCode = NGHTTP2_CANCEL);

	// --- called by FNghttp2Stream ---

	// Re-arm a deferred data provider (after SendMessage / SendWritesDone) then flush.
	void ResumeStreamData(int32 StreamId);
	// Submit an RST_STREAM with the given nghttp2 error code, then flush.
	void ResetStream(int32 StreamId, uint32 ErrorCode);
	// Owning thread. Acknowledges NumBytes of received DATA for StreamId (nghttp2_session_consume) that a stream
	// delivered later than its OnDataChunkRecv (FNghttp2Stream::DeferConsume), then flushes the WINDOW_UPDATE. Safe
	// after the stream closed (credits the connection window only) and after the connection shut down (no-op).
	void ConsumeReceivedBytes(int32 StreamId, int32 NumBytes);
	// True once the byte transport is connected (HTTP/2 bytes flow). Before that a stream's RST_STREAM cannot
	// reach the server, so FNghttp2Stream::Cancel closes the stream locally.
	bool IsReady() const { return State == EGrpcConnectivityState::Ready; }
	void CancelPendingStream(FNghttp2Stream* Stream);

private:
	FNghttp2Connection(
		const TSharedRef<IGrpcByteTransport, ESPMode::ThreadSafe>& InByteTransport,
		const FString& InHost, uint16 InPort, const FString& InAuthority, const FString& InScheme,
		const FGrpcConnectionPolicy& InPolicy, FOnStateChanged InOnStateChanged, TSharedRef<IGrpcPumpHost> InPumpHost);

	// HTTP/2 PING keepalive (FGrpcConnectionPolicy.KeepAlive*). Timers accumulate pump-host clock delta (so
	// tests can fast-forward by pumping with a large delta), NOT wall-clock.
	void DriveKeepAlive(double DeltaTime);

	// Idle-timeout (FGrpcConnectionPolicy.IdleTimeoutSeconds): self-shutdown after no active streams for
	// the configured duration. Same virtual-clock model as keepalive.
	void DriveIdleTimeout(double DeltaTime);

	// One-time session/SETTINGS/connect bootstrap (called by Create after the shared ref exists so the
	// ticker can capture a TWeakPtr).
	void Initialize();

	// The pump (returns true to keep ticking, false to unregister).
	bool Tick(float DeltaTime);

	// Reports this connection's readiness interest to the pump host (transport thread; no-op on the game-thread
	// host): the byte transport's socket interest, plus write interest while SendPending holds a partial tail (the transport reports blocked writes),
	// bReadyNow while nghttp2 has output the socket can take or deferred work is queued, and the next keepalive /
	// idle / connect deadline. Empty once shut down or failed (the socket is gone). Called at the end of each Tick
	// and after a PumpSend that ran outside Tick.
	void UpdatePumpInterest();
	// Seconds (pump-host clock) until the next time-driven Tick action; negative: none.
	double ComputeNextDeadlineSeconds(EGrpcByteConnState ByteState) const;
	// Clears the interest (the byte transport closed its socket) and wakes the loop so the owning transport reacts
	// in the next pass.
	void ClearPumpInterestAndWake();

	// Pump outbound bytes: mem_send2 -> ByteTransport->Write, buffering partial/Waiting tail.
	void PumpSend();
	void PumpSendNow(); // the mem_send2 loop (depth 0 only)
	// Pump inbound bytes: ByteTransport->Read -> mem_recv2 until Waiting/Closed.
	void PumpRecv();

	// Map the byte-transport state to EGrpcConnectivityState and broadcast on change.
	void UpdateConnectivityFromByteState(EGrpcByteConnState ByteState);
	void SetState(EGrpcConnectivityState NewState);

	// Fail every live stream (e.g. on connection drop) with the given nghttp2 error code, then clear the
	// map. Drives OnStreamClosed -> OnClosed for each.
	// UnsentErrorCode applies to queued / deferred streams that never reached the session.
	void FailAllStreams(uint32 Http2ErrorCode, uint32 UnsentErrorCode);
	// A failed connection attempt (or a dead peer, e.g. keepalive timeout): TransientFailure, and the transport
	// reconnects after backoff. Logs one Warning with Reason (short, static) and the optional Detail.
	void FailConnection(const TCHAR* Reason, const TCHAR* Detail = nullptr);
	// The byte transport ended (EOF, peer close, I/O error) or the session ended. An established connection (the
	// peer's SETTINGS arrived, or it sent GOAWAY) ends terminally instead of failing (grpc-core: the subchannel
	// goes IDLE): live streams close with LiveStreamErrorCode, queued / deferred ones Unavailable, the state becomes
	// Shutdown and the transport opens a new connection on demand with no backoff (logged once at Log with Reason and
	// the optional Detail). Otherwise FailConnection.
	void LoseConnection(const TCHAR* Reason, const TCHAR* Detail = nullptr, uint32 LiveStreamErrorCode = NGHTTP2_REFUSED_STREAM);
	// Once nghttp2 neither wants to read nor write, the session is over: a connection error made nghttp2 queue
	// GOAWAY and stop processing (mem_recv2 / mem_send2 still return >= 0), or a GOAWAY exchange finished. Ends the
	// connection (cleanly when drained after a received GOAWAY, else LoseConnection) so streams still in flight
	// complete at once instead of hanging until their deadline. Depth 0 only. Returns true when it ended it.
	bool EndConnectionIfSessionFinished();
	void ActivatePendingStreams();
	// True when another stream may be submitted to nghttp2 now (counts only in-flight streams, so a stream
	// being activated from a queue does not count against itself).
	bool HasSubmitSlot() const { return StreamMap.Num() < GetEffectiveMaxConcurrentStreams(); }
	// The normal StartStream decision for a bound stream: submit, queue (subject to the queue cap) or reject.
	void AdmitStream(const FString& Path, const TSharedRef<FNghttp2Stream>& Stream);
	// Admit streams started from inside a session call, then activate queued streams. Runs once the
	// session call has returned (depth 0).
	void FlushDeferredWork();
	void SubmitStream(const FString& Path, const TSharedRef<FNghttp2Stream>& Stream);

	// Stream map helpers.
	TSharedPtr<FNghttp2Stream> GetStream(int32 StreamId) const;
	void RemoveStream(int32 StreamId);

	// Deliver a terminal OnClosed(Unavailable) on the next core tick to a stream that was never opened on
	// the wire (StartStream failed: session gone/shutdown, or submit_request2 error). The call layer binds
	// its OnClosed AFTER StartStream returns and only observes that delegate, so without this the call's
	// TFuture would hang forever. Deferred to the next tick so the binding is in place when it fires.
	void DeliverOrphanClose(const TSharedRef<FNghttp2Stream>& Stream);

	// Resolves the FNghttp2Stream for a callback's stream id (via stream_user_data, else the map).
	FNghttp2Stream* ResolveStream(nghttp2_session* Session, int32 StreamId) const;

public:
	// --- static nghttp2 callbacks (user_data == FNghttp2Connection*) ---
	// Public so the file-local callbacks builder in Nghttp2Connection.cpp can take their addresses; they
	// are not part of any external API (the whole backend is opaque, selected by name "nghttp2").
	static int OnBeginHeaders(nghttp2_session* Session, const nghttp2_frame* Frame, void* UserData);
	static int OnHeaderCallback(nghttp2_session* Session, const nghttp2_frame* Frame,
		nghttp2_rcbuf* Name, nghttp2_rcbuf* Value, uint8_t Flags, void* UserData);
	static int OnFrameRecv(nghttp2_session* Session, const nghttp2_frame* Frame, void* UserData);
	static int OnDataChunkRecv(nghttp2_session* Session, uint8_t Flags, int32_t StreamId,
		const uint8_t* Data, size_t Len, void* UserData);
	static int OnStreamClose(nghttp2_session* Session, int32_t StreamId, uint32_t ErrorCode, void* UserData);

private:
	TSharedRef<IGrpcByteTransport, ESPMode::ThreadSafe> ByteTransport;
	nghttp2_session* Session = nullptr; // owned; freed via nghttp2_session_del in dtor

	FString Host;
	FString Authority;
	FString Scheme;
	uint16 Port = 443;

	TMap<int32, TSharedRef<FNghttp2Stream>> StreamMap;
	struct FPendingStream
	{
		FString Path;
		TSharedRef<FNghttp2Stream> Stream;
	};
	TArray<FPendingStream> PendingStreams;
	// Streams started from inside a session call, awaiting FlushDeferredWork.
	TArray<FPendingStream> DeferredStreams;

	// RE-ENTRANCY GUARD. nghttp2 delivers our callbacks (OnDataChunkRecv / OnStreamClose -> user delegates)
	// synchronously from INSIDE nghttp2_session_mem_recv2 / mem_send2, and mem_send2 / mem_recv2 /
	// submit_request2 must not be called again from within a callback. User code legitimately starts,
	// cancels or chains calls from those delegates, so while SessionCallDepth > 0: StartStream only
	// records the stream in DeferredStreams (not subject to the queue cap) and PumpSend only records
	// bSendDeferred. The flush runs once the session call returns.
	struct FSessionCallScope
	{
		explicit FSessionCallScope(FNghttp2Connection& InConnection) : Connection(InConnection)
		{
			++Connection.SessionCallDepth;
		}
		~FSessionCallScope() { --Connection.SessionCallDepth; }
		FNghttp2Connection& Connection;
	};
	int32 SessionCallDepth = 0;
	bool bSendDeferred = false;      // a PumpSend was requested while inside a session call
	bool bFlushingDeferred = false;  // FlushDeferredWork is running (no recursive flush)

	TArray<uint8> SendPending;       // partial-write tail awaiting retry
	bool bSendPartial = false;       // last write was partial (not blocked): needs socket-writable to continue
	uint8 RecvBuffer[16 * 1024];     // inbound staging fed to mem_recv2
	bool bRecvBudgetExhausted = false; // the last PumpRecv stopped at GrpcMaxRecvBytesPerPump: run again at once
	bool bManualWindowUpdate = false;  // the session was created with no automatic WINDOW_UPDATE (consume after delivery)

	EGrpcConnectivityState State = EGrpcConnectivityState::Idle;
	FOnStateChanged OnStateChanged;
	FOnTooManyPings OnTooManyPings;
	FGrpcConnectionPolicy Policy;
	TSharedRef<IGrpcPumpHost> PumpHost;

	// Keepalive PING bookkeeping (virtual-clock, accumulated from tick delta).
	double SecondsSinceLastRecv = 0.0;  // reset on any inbound frame; drives when to PING
	double SecondsSincePingSent = 0.0;  // time since the outstanding PING; drives the PONG timeout
	bool bKeepAlivePingPending = false; // a PING is awaiting its ACK (PONG)
	uint64 PingSequence = 0;
	uint8 PendingPingData[8] = {};
	double SecondsIdle = 0.0;           // time with no active streams; drives idle-timeout close
	bool bGoawayReceived = false;       // peer sent GOAWAY: drain in-flight, accept no new streams
	bool bEstablished = false;          // the peer's SETTINGS arrived: a later transport loss is not a failed connect
	int32 LastGoawayStreamId = MAX_int32;
	bool bFailed = false;
	// Consecutive failed connect attempts of the owning transport before this one (0: first of a streak, logs a Warning).
	// Reset to 0 when this connection reaches Ready.
	int32 FailedAttemptsBefore = 0;
	double SecondsConnecting = 0.0;

	FDelegateHandle PumpHandle;
	double LastPumpNow = 0.0;
	bool bInTick = false; // Tick is running (it reports the interest itself at the end)
	bool bSettingsSubmitted = false; // SETTINGS queued once
	bool bShutdown = false;

public:
	// Called by OnFrameRecv (static callback) to record inbound liveness / clear a pending keepalive PING.
	void NotifyInboundFrame(bool bWasPingAck);
};

} // namespace UE::Grpc::Nghttp2
