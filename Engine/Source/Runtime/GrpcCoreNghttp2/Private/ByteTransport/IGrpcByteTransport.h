// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"

class FSocket;

// SEAM (FROZEN): IGrpcByteTransport is the single abstraction that decouples the nghttp2 session
// (FNghttp2Connection) from the underlying byte plumbing (FSocket/OpenSSL). It moves opaque,
// post-TLS plaintext bytes in and out. This is what lets unit tests substitute an in-memory pipe
// for the real socket/TLS stack so a full unary/streaming/multiplexed RPC can run with NO sockets
// and NO network.
//
// THREADING MODEL (FROZEN): the byte-transport is NON-BLOCKING and SINGLE-THREADED, driven entirely
// by FNghttp2Connection on its pump host (the game-thread FTSTicker, or the transport thread).
// Every method below is called only from that thread. The one exception is the wake callback
// (SetWakeCallback): it may fire on any thread (for example a DNS worker) and must only wake the host.
// In GameThread mode the call-layer delegates run on the game thread, like the loopback path.
//
// This header is PRIVATE to GrpcCoreNghttp2 (no GRPCCORENGHTTP2_API export): the backend is opaque
// and selected through the transport registry by the name "nghttp2". Tests reach the seam via
// FNghttp2Transport::SetByteTransportFactory.

namespace UE::Grpc::Nghttp2
{

// Result of a byte-transport operation. Mirrors the IoStore HttpClient FOutcome shape but local and
// minimal: it carries only what FNghttp2Connection needs to pump nghttp2.
enum class EGrpcByteStatus : uint8
{
	Ok,			// operation succeeded; NumBytes is meaningful for Read/Write
	Waiting,	// would block; retry next tick (no progress this call)
	Error,		// unrecoverable error (see Message/Code)
	Closed,		// peer closed the connection cleanly
};

struct FGrpcByteResult
{
	EGrpcByteStatus Status = EGrpcByteStatus::Waiting;
	// Bytes written/read when Status == Ok.
	int32 NumBytes = 0;
	// Diagnostic only (lifetime: static string literal).
	const TCHAR* Message = nullptr;
	int32 Code = 0;
	// Diagnostic only: a native error word (e.g. the OpenSSL last error) when non-zero.
	uint32 NativeCode = 0;

	static FGrpcByteResult Ok(int32 N = 0)
	{
		FGrpcByteResult R; R.Status = EGrpcByteStatus::Ok; R.NumBytes = N; return R;
	}
	static FGrpcByteResult Waiting()
	{
		FGrpcByteResult R; R.Status = EGrpcByteStatus::Waiting; return R;
	}
	static FGrpcByteResult Closed()
	{
		FGrpcByteResult R; R.Status = EGrpcByteStatus::Closed; return R;
	}
	static FGrpcByteResult MakeError(const TCHAR* Msg, int32 Code = 0, uint32 NativeCode = 0)
	{
		FGrpcByteResult R; R.Status = EGrpcByteStatus::Error; R.Message = Msg; R.Code = Code; R.NativeCode = NativeCode; return R;
	}

	bool IsOk() const		{ return Status == EGrpcByteStatus::Ok; }
	bool IsWaiting() const	{ return Status == EGrpcByteStatus::Waiting; }
	bool IsError() const	{ return Status == EGrpcByteStatus::Error; }
	bool IsClosed() const	{ return Status == EGrpcByteStatus::Closed; }
};

// Connection state of the byte-transport. FNghttp2Connection maps this onto EGrpcConnectivityState
// (Idle->Idle, Connecting/Handshaking->Connecting, Connected->Ready, Failed->TransientFailure,
// Closed->Shutdown) and broadcasts the change via OnConnectivityStateChanged.
enum class EGrpcByteConnState : uint8
{
	Idle,			// no connect attempted yet
	Connecting,		// TCP connect in flight
	Handshaking,	// TLS + ALPN handshake in flight
	Connected,		// ALPN 'h2' negotiated; ready for HTTP/2 bytes
	Failed,			// connect/handshake failed
	Closed,			// closed (locally or by peer)
};

// What a pump wants the transport thread to wait for before its next run (socket-readiness wakeups). A pump
// reports it after each run through IGrpcPumpHost::SetPumpInterest; the transport thread then sleeps in
// ISocketSubsystem::QuerySocketStateMany on every reported socket plus its wake socket.
struct FGrpcSocketInterest
{
	// The socket to wait on (null: none, e.g. DNS still resolving or an in-memory transport). Only valid until the
	// owner closes it: the owner must report a new interest (or an empty one) before or when it closes the socket.
	FSocket* Socket = nullptr;
	// Wake when Socket is readable (connection open) / writable (connect in progress or output blocked). Write
	// interest must only be set while output is pending: a writable socket makes the wait return at once.
	bool bWantRead = false;
	bool bWantWrite = false;
	// Work is possible right now without any socket event (TLS plaintext already buffered in OpenSSL, unread
	// in-memory bytes, a completed DNS lookup, deferred local work): the loop must not sleep.
	bool bReadyNow = false;
	// Polling fallback only (no readiness wait): keep the short polling interval while set (streams or a
	// handshake live). Ignored by the readiness wait.
	bool bPollingActive = false;
	// Run the pump again after this many seconds (pump-host clock) even without a socket event: keepalive,
	// idle-timeout, connect-timeout and reconnect-backoff deadlines. Negative: no deadline.
	double WakeAfterSeconds = -1.0;
};

// The byte-transport seam (FROZEN signatures). All methods are called only from the connection's
// pump host thread (see THREADING MODEL above).
class IGrpcByteTransport : public TSharedFromThis<IGrpcByteTransport, ESPMode::ThreadSafe>
{
public:
	virtual ~IGrpcByteTransport() = default;

	// Begin an async connect to Host:Port. Authority is the :authority value, used for SNI / cert
	// host validation and ALPN. Non-blocking: returns immediately; progress is observed via
	// Tick()/GetState(). Idempotent if already connecting/connected.
	virtual void Connect(const FString& Host, uint16 Port, const FString& Authority) = 0;

	// Drive connect + TLS/ALPN handshake one step. MUST be called every tick until
	// GetState() >= Connected or Failed. After Connected, Tick is a no-op returning Ok. Returns
	// Waiting while handshaking, Ok when Connected, Error on failure (and sets State == Failed).
	virtual FGrpcByteResult Tick() = 0;

	// Non-blocking write of opaque bytes (post-TLS plaintext; the impl encrypts). Returns Ok(NumBytes
	// written, may be partial), Waiting (would block — caller retries the unwritten tail next tick),
	// or Error/Closed. The caller (FNghttp2Connection) owns retry of partial/Waiting writes.
	virtual FGrpcByteResult Write(TArrayView<const uint8> Bytes) = 0;

	// Non-blocking read into Out (capacity Out.Num()). Returns Ok(NumBytes read > 0), Waiting (no data
	// now), Closed (peer closed), or Error. NEVER returns Ok with NumBytes == 0.
	virtual FGrpcByteResult Read(TArrayView<uint8> Out) = 0;

	// Graceful close (TLS close_notify best-effort + socket shutdown/close). Idempotent.
	virtual void Close() = 0;

	virtual EGrpcByteConnState GetState() const = 0;

	// The ALPN protocol negotiated ('h2' expected). Empty until the handshake completes. The real impl
	// fills this from SSL_get0_alpn_selected; the in-memory test pipe returns 'h2'.
	virtual FString GetNegotiatedAlpn() const = 0;

	// Readiness interest for the transport-thread wait (see FGrpcSocketInterest). Called on the owning thread
	// after each pump. Default: no socket, nothing ready (the connection still adds its own work).
	virtual FGrpcSocketInterest GetSocketInterest() const { return FGrpcSocketInterest(); }

	// Called by the owner before Connect. The transport invokes Wake (any thread, possibly inline) whenever work
	// becomes possible without a socket event the owner already waits on: async DNS completed, in-memory data
	// arrived. Wake never keeps the transport thread alive and is a no-op in GameThread mode. Default: ignored.
	virtual void SetWakeCallback(TFunction<void()> Wake) {}
};

} // namespace UE::Grpc::Nghttp2
