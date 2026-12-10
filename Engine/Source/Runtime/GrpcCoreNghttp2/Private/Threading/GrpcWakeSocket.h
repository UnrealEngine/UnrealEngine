// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

#include <atomic>

class FInternetAddr;
class FSocket;
class ISocketSubsystem;

namespace UE::Grpc::Nghttp2
{
// Cross-thread wake for a thread that sleeps in ISocketSubsystem::QuerySocketStateMany: a loopback UDP socket
// pair created through ISocketSubsystem (portable to every platform that supports the readiness wait; no
// EventLoop module dependency, same idea as UE::EventLoop::FEventLoopNotifierSocket). The waiting thread adds
// GetSocket() to its poll set for Readable; Notify() sends one datagram to it.
//
// Coalescing: Notify() sends only when no wake is pending (atomic flag), so a burst of notifications costs one
// datagram. Drain() reads every pending datagram and only THEN clears the flag, so a Notify racing the drain
// either sends a fresh datagram (the next wait returns at once) or happened before the flag was cleared, in
// which case the waiting thread re-checks its queues after Drain() and sees the work that notification
// announced (Notify always runs after the work was published). No wake is lost.
//
// Two sockets: the receive socket is touched only by the waiting thread (poll, recv); the send socket is connected
// to it (send() is cheaper than sendto()) and used by notifiers under a lock (FSocket keeps non-atomic bookkeeping,
// so one FSocket is never used by two threads at once).
//
// The receive socket is connected to the send socket's address where the platform supports it (only datagrams from
// the send socket are accepted, nothing else on the loopback can inject wakes). If the connected pair fails its
// self-test, Create falls back to an unconnected receive socket (a stray loopback datagram then only causes one extra
// loop pass).
//
// Cost: a Notify that wakes a thread blocked in select() is expensive on Windows (measured about 65 us on the
// notifying thread for loopback UDP, about 97 us for loopback TCP, vs about 6 us when nobody waits), so Notify is
// skipped while a wake is already pending. A failed send (receive buffer full, which means datagrams are already pending) clears the flag so the
// next Notify retries.
//
// Recovery: a datagram that was sent but never arrived would leave the flag set, and every later Notify would skip
// its send. The waiting thread therefore calls ClearStalePending() when a wait that could sleep ended without the
// receive socket readable (after that wait it re-checks its queues, so no wake is lost); the safety-net timeout bounds
// the delay of the notification whose datagram was lost. A receive socket in error (for example after a mobile
// suspend) is replaced by Reopen().
class FGrpcWakeSocket
{
public:
	// Creates the pair bound to the IPv4 loopback and verifies that a datagram arrives. Null on any failure
	// (the caller falls back to polling). On failure the optional outputs give the failed step with its socket error,
	// and whether the failure may be transient: a setup call (socket, bind, connect) that kept failing with a resource
	// shortage (SE_ENOBUFS) through the retries, or a self-test datagram that did not arrive. Other setup failures are
	// not transient (the platform cannot create the pair).
	static TUniquePtr<FGrpcWakeSocket> Create(ISocketSubsystem& Subsystem, FString* OutFailureReason = nullptr, bool* bOutTransientFailure = nullptr);

	~FGrpcWakeSocket();

	// Any thread. Cheap when a wake is already pending. No-op after Shutdown().
	void Notify();

	// Waiting thread only, after the wait reported GetSocket() readable. Returns the bytes drained.
	int32 Drain();

	// Waiting thread only, after a wait that could sleep ended with GetSocket() not readable: clears a pending flag
	// whose datagram was lost, so the next Notify sends again. The caller must re-check its queues afterwards (work
	// announced by a notification that set the flag is then picked up). Returns whether the flag was set.
	bool ClearStalePending();

	// Waiting thread only: replaces both sockets with a freshly created and self-tested pair (the receive socket
	// reported an error). Notify may race it: a notifier holds the send lock, so it uses either the old or the new
	// pair. Returns false (old sockets kept) when the new pair could not be created. Blocks up to two self-test
	// timeouts (2 x 500 ms, see Create) on failure.
	bool Reopen();

	// Waiting thread only. Null after Shutdown().
	FSocket* GetSocket() const { return RecvSocket; }

	// Destroys both sockets (waiting thread, after its loop exited; or the owner's destructor). Notify() may race
	// it from other threads: it then does nothing.
	void Shutdown();

	// Test-only: bytes waiting on the receive socket (waiting thread only, or while it is blocked elsewhere).
	uint32 GetPendingBytesForTesting() const;
	// Test-only: whether a wake is flagged as pending.
	bool IsWakePendingForTesting() const { return bPending.load(); }
	// Test-only: number of datagrams sent / sends that failed.
	uint64 GetSendCountForTesting() const { return SendCount.load(); }
	// Test-only: make every following send fail (simulates a lost or full wake socket) until cleared.
	void SetFailSendsForTesting(bool bFail) { bFailSendsForTesting.store(bFail); }
	// Test-only: every following Notify sets the pending flag but sends nothing, i.e. a datagram that was sent and
	// lost (the flag stays set, unlike a failed send), until cleared.
	void SetLoseSendsForTesting(bool bLose) { bLoseSendsForTesting.store(bLose); }

	// Test-only: simulated receive-socket error. The waiting thread treats every wait as returning at once with Error
	// on GetSocket() (what poll() does for a socket in error). UntilReopen: a successful Reopen() clears it.
	// Persistent: Reopen() fails and the error stays.
	enum class ESimulatedError : uint8
	{
		None,
		UntilReopen,
		Persistent,
	};
	void SetSimulatedErrorForTesting(ESimulatedError Error) { SimulatedError.store((uint8)Error); }
	ESimulatedError GetSimulatedErrorForTesting() const { return (ESimulatedError)SimulatedError.load(); }
	// Test-only: successful Reopen() calls.
	int32 GetReopenCountForTesting() const { return ReopenCount.load(); }

	FGrpcWakeSocket(const FGrpcWakeSocket&) = delete;
	FGrpcWakeSocket& operator=(const FGrpcWakeSocket&) = delete;

private:
	explicit FGrpcWakeSocket(ISocketSubsystem& InSubsystem) : Subsystem(InSubsystem) {}

	enum class ECreateFailure : uint8
	{
		None,
		Setup,          // socket, bind, non-blocking or connect failed
		TransientSetup, // the same with SE_ENOBUFS: retried after a short pause
		SelfTest,       // set up, but the self-test datagram did not arrive: worth one unconnected attempt
	};
	// Retries of a TransientSetup failure in Create, and the pause before each (only paid while the error lasts).
	static constexpr int32 MaxTransientSetupRetries = 3;
	static constexpr float TransientSetupRetryDelaySeconds = 0.01f;

	// One creation attempt. bConnectRecv: connect the receive socket to the send socket's address. On failure
	// OutFailure tells which step failed and OutReason names it with its socket error.
	static TUniquePtr<FGrpcWakeSocket> CreatePair(ISocketSubsystem& Subsystem, bool bConnectRecv, ECreateFailure& OutFailure, FString& OutReason);

	ISocketSubsystem& Subsystem;
	FSocket* RecvSocket = nullptr; // waiting thread only
	FCriticalSection SendLock;
	FSocket* SendSocket = nullptr; // guarded by SendLock
	TSharedPtr<FInternetAddr> RecvAddr; // immutable after Create
	std::atomic<bool> bPending{false};
	std::atomic<uint64> SendCount{0};
	std::atomic<bool> bFailSendsForTesting{false};
	std::atomic<bool> bSendFailureWarned{false};
	std::atomic<bool> bLoseSendsForTesting{false};
	std::atomic<uint8> SimulatedError{0};
	std::atomic<int32> ReopenCount{0};
};
}
