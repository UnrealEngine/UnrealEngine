// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Nghttp2/Nghttp2Transport.h"
#include "GrpcCore/GrpcCalls.h"
#include "GrpcCore/GrpcCoreModule.h"
#include "Nghttp2/Nghttp2Connection.h"
#include "Nghttp2/Nghttp2Stream.h"
#include "Nghttp2/Nghttp2StreamProxy.h"
#include "ByteTransport/FSocketByteTransport.h"
#include "GrpcCoreNghttp2/GrpcCoreNghttp2Module.h"
#include "Threading/GrpcTransportSettings.h"
#include "Threading/GrpcTransportThread.h"
#include "SocketSubsystem.h"
#include "SslModule.h"

namespace UE::Grpc::Nghttp2
{

TSharedRef<FNghttp2Transport> FNghttp2Transport::Create(const FGrpcConnectionPolicy& InPolicy)
{
	LLM_SCOPE_BYTAG(GrpcCore);
	TSharedPtr<FGrpcTransportThread, ESPMode::ThreadSafe> Thread;
	bool bUseTransportThread = ShouldUseTransportThread(InPolicy.ThreadPolicy);
	if (bUseTransportThread && WouldFirstLoadTransportModulesOffGameThread(!InPolicy.bUsePlaintext))
	{
		// Loading Sockets/SSL for the first time on the transport thread asserts (NotLoadedByGameThread), and we
		// cannot load them from this thread. Run this transport in GameThread mode instead. Rarely reachable now:
		// FGrpcCoreNghttp2Module::StartupModule loads both modules; this remains a defense for a transport created
		// before the module started (and is exercised through the module-load test seam).
		static std::atomic<bool> bWarned{false};
		if (!bWarned.exchange(true))
		{
			UE_LOGF(LogGrpcNghttp2, Warning, "gRPC transport created off the game thread before the Sockets/SSL modules were loaded; using GameThread mode. Create the first transport on the game thread to use the transport thread.");
		}
		else
		{
			UE_LOGF(LogGrpcNghttp2, Verbose, "gRPC transport created off the game thread before the Sockets/SSL modules were loaded; using GameThread mode.");
		}
		bUseTransportThread = false;
	}
	if (bUseTransportThread)
	{
		Thread = FGrpcTransportThread::Acquire();
	}
	if (Thread.IsValid() && IsInGameThread())
	{
		// In TransportThread mode the socket byte transport connects (ISocketSubsystem::Get) and creates its TLS
		// context (FSslModule::Get) on the transport thread, but both may load their module only on the game
		// thread (they assert otherwise). Load them here while we can: transports are normally created on the
		// game thread.
		ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
#if WITH_SSL
		if (!InPolicy.bUsePlaintext)
		{
			FSslModule::Get();
		}
#endif
	}
	TSharedRef<IGrpcPumpHost> Host = Thread.IsValid() ? MakeTransportThreadPumpHost(Thread.ToSharedRef()) : MakeGameThreadPumpHost();
	TSharedPtr<IGrpcExecutionContext> TransportContext;
	if (Thread.IsValid())
	{
		TransportContext = Thread->AsExecutionContext();
	}
	TSharedRef<FNghttp2Transport> Transport = MakeShareable(new FNghttp2Transport(InPolicy, MoveTemp(Host), MoveTemp(TransportContext)));
	TWeakPtr<FNghttp2Transport> WeakTransport = Transport;
	if (Thread.IsValid())
	{
		// Registered before any command of this transport can be posted, so a stop always finds it.
		Transport->TransportThread = Thread;
		Transport->StopHookHandle = Thread->AddStopHook([WeakTransport]()
		{
			if (TSharedPtr<FNghttp2Transport> Self = WeakTransport.Pin())
			{
				Self->ShutdownForTransportThreadStop();
			}
		});
	}
	Transport->LastPumpNow = Transport->PumpHost->NowSeconds();
	Transport->PumpHandle = Transport->PumpHost->AddPump(
		[WeakTransport](double Now)
		{
			TSharedPtr<FNghttp2Transport> Self = WeakTransport.Pin();
			if (!Self.IsValid())
			{
				return false;
			}
			const float DeltaTime = float(Now - Self->LastPumpNow);
			Self->LastPumpNow = Now;
			return Self->Tick(DeltaTime);
		});
	return Transport;
}

FNghttp2Transport::FNghttp2Transport(const FGrpcConnectionPolicy& InPolicy, TSharedRef<IGrpcPumpHost> InPumpHost, TSharedPtr<IGrpcExecutionContext> InTransportContext)
	: Policy(InPolicy)
	, PumpHost(MoveTemp(InPumpHost))
	, bUseTransportThread(InTransportContext.IsValid())
	, TransportContext(MoveTemp(InTransportContext))
	, NextReconnectBackoff(FMath::Max(0.0, InPolicy.InitialReconnectBackoffSeconds))
	, CurrentAttemptBackoff(NextReconnectBackoff)
	, KeepAliveIntervalSeconds(InPolicy.KeepAliveIntervalSeconds)
{
	// Default byte-transport factory makes the real FSocket+OpenSSL impl. Tests override this.
	ByteTransportFactory = [InPolicy](const FString& InHost, uint16 InPort, const FString& InAuth) -> TSharedRef<IGrpcByteTransport, ESPMode::ThreadSafe>
	{
		return FSocketByteTransport::Create(InHost, InPort, InAuth, InPolicy);
	};
}

FNghttp2Transport::~FNghttp2Transport()
{
	PumpHost->RemovePump(PumpHandle);
	if (TransportThread.IsValid())
	{
		TransportThread->RemoveStopHook(StopHookHandle);
	}
	if (bUseTransportThread && !PumpHost->IsCurrent())
	{
		// Connections are transport-thread state: shut them down there (live streams close Cancelled and
		// reach their proxies). Cross-thread posts are refused once the thread is stopping; the destructor then
		// falls back to WaitForRunFinished (bounded 5 s) and shuts the connections down off-thread.
		using FConnections = TArray<TSharedRef<FNghttp2Connection, ESPMode::ThreadSafe>>;
		TSharedRef<FConnections> Doomed = MakeShared<FConnections>(MoveTemp(Connections));
		Connections.Reset();
		auto ShutdownAll = [Doomed]()
		{
			FConnections Local = MoveTemp(*Doomed);
			Doomed->Reset();
			for (const TSharedRef<FNghttp2Connection, ESPMode::ThreadSafe>& Conn : Local)
			{
				Conn->Shutdown();
			}
		};
		TUniqueFunction<void()> Command = UE::Grpc::Private::MakeContextTask(ShutdownAll, ShutdownAll);
		if (!TransportThread->TryPost(Command))
		{
			// The thread stopped. Its final drain may still be running commands that reach these connections,
			// so wait for the loop to exit before touching them here.
			if (TransportThread->WaitForRunFinished(5.0))
			{
				Command = nullptr; // dropped path: shuts the connections down on this thread
			}
			else
			{
				UE_LOGF(LogGrpcNghttp2, Warning, "gRPC transport thread still running 5 s after its stop; leaking %d connection(s) of a released transport", Doomed->Num());
				new TUniqueFunction<void()>(MoveTemp(Command));
			}
		}
		return;
	}
	for (const TSharedRef<FNghttp2Connection, ESPMode::ThreadSafe>& Conn : Connections)
	{
		Conn->Shutdown();
	}
	Connections.Reset();
}

void FNghttp2Transport::ParseAuthority()
{
	// "host", "host:port", "[ipv6]", or "[ipv6]:port".
	Host = Authority;
	Port = (Scheme == TEXT("http")) ? 80 : 443;

	int32 ColonIdx = INDEX_NONE;
	if (Authority.FindLastChar(TEXT(':'), ColonIdx))
	{
		const FString HostPart = Authority.Left(ColonIdx);
		const FString PortPart = Authority.Mid(ColonIdx + 1);
		// A bare IPv6 address may also end in digits; only brackets permit an IPv6 port.
		if (PortPart.Len() > 0 && PortPart.IsNumeric() &&
			(!HostPart.Contains(TEXT(":")) || (HostPart.StartsWith(TEXT("[")) && HostPart.EndsWith(TEXT("]")))))
		{
			Host = HostPart;
			const int32 ParsedPort = FCString::Atoi(*PortPart);
			if (ParsedPort > 0 && ParsedPort <= 65535)
			{
				Port = (uint16)ParsedPort;
			}
		}
	}
	// RFC 3986 brackets are delimiters, not part of the IPv6 address sent to the resolver.
	if (Host.StartsWith(TEXT("[")) && Host.EndsWith(TEXT("]")))
	{
		Host = Host.Mid(1, Host.Len() - 2);
	}
}

bool FNghttp2Transport::IsSchemeAllowedByPolicy(const FString& InScheme) const
{
	return (Policy.bUsePlaintext && InScheme == TEXT("http")) || (!Policy.bUsePlaintext && InScheme == TEXT("https"));
}

bool FNghttp2Transport::ConnectIfIdle(const FString& InAuthority, const FString& InScheme)
{
	if (!IsSchemeAllowedByPolicy(InScheme))
	{
		UE_LOGF(LogGrpcNghttp2, Error, "nghttp2 scheme '%ls' does not match the connection policy (bUsePlaintext=%d): not connecting. Set ConnectionPolicy.bUsePlaintext for http, or use https.", *InScheme, Policy.bUsePlaintext ? 1 : 0);
		return false;
	}
	if (PumpHost->IsCurrent())
	{
		ConnectIfIdleOnOwningThread(InAuthority, InScheme);
		return true;
	}
	// The pool (and the authority pin) belong to the owning thread: run it there.
	TWeakPtr<FNghttp2Transport> WeakSelf = StaticCastSharedRef<FNghttp2Transport>(AsShared());
	PumpHost->Post([WeakSelf, InAuthority, InScheme]()
	{
		if (TSharedPtr<FNghttp2Transport> Self = WeakSelf.Pin())
		{
			Self->ConnectIfIdleOnOwningThread(InAuthority, InScheme);
		}
	});
	return true;
}

void FNghttp2Transport::ConnectIfIdleOnOwningThread(const FString& InAuthority, const FString& InScheme)
{
	check(PumpHost->IsCurrent());
	LLM_SCOPE_BYTAG(GrpcCore);
	if (!bAuthorityPinned)
	{
		Authority = InAuthority;
		Scheme = InScheme;
		ParseAuthority();
		bAuthorityPinned = true;
	}
	else if (InAuthority != Authority || InScheme != Scheme)
	{
		UE_LOGF(LogGrpcNghttp2, Warning, "nghttp2 ConnectIfIdle for '%ls://%ls' ignored: the transport is pinned to '%ls://%ls'", *InScheme, *InAuthority, *Scheme, *Authority);
		return;
	}
	if (bReconnectPending)
	{
		return; // the backoff timer reconnects on its own
	}
	// Reap terminal (idle-timeout / GOAWAY-drained) connections, as AcquireConnectionForNewStream does.
	RemoveAndShutdownConnections([](const FNghttp2Connection& Conn) { return Conn.IsTerminal(); });
	bool bHasAccepting = false;
	bool bHasFailed = false;
	for (const TSharedRef<FNghttp2Connection, ESPMode::ThreadSafe>& Conn : Connections)
	{
		bHasAccepting |= Conn->IsAcceptingNewStreams();
		bHasFailed |= Conn->IsFailed();
	}
	if (!bHasAccepting && !bHasFailed)
	{
		CreateConnection(); // connects at once; broadcasts Connecting, then Ready
		return;
	}
	// Already connecting/ready, or a failed subchannel that Tick moves into reconnect backoff.
	RefreshConnectivityState();
}

TSharedRef<FNghttp2Connection, ESPMode::ThreadSafe> FNghttp2Transport::CreateConnection()
{
	TSharedRef<IGrpcByteTransport, ESPMode::ThreadSafe> ByteTransport = ByteTransportFactory(Host, Port, Authority);

	// Bubble connection state changes up to the transport's multicast delegate.
	TWeakPtr<FNghttp2Transport> WeakSelf = StaticCastSharedRef<FNghttp2Transport>(AsShared());
	FNghttp2Connection::FOnStateChanged OnStateChanged = [WeakSelf](EGrpcConnectivityState NewState)
	{
		if (TSharedPtr<FNghttp2Transport> Self = WeakSelf.Pin())
		{
			if (NewState == EGrpcConnectivityState::Ready)
			{
				Self->NextReconnectBackoff = FMath::Max(0.0, Self->Policy.InitialReconnectBackoffSeconds);
				Self->ConsecutiveFailedAttempts = 0;
			}
			Self->BroadcastConnectivityState(Self->RefreshConnectivityState());
		}
	};

	// GOAWAY(ENHANCE_YOUR_CALM, "too_many_pings"): back off the keepalive interval for every later connection of
	// this transport (grpc-core: x2 per GOAWAY). Runs on the owning thread, like CreateConnection.
	FNghttp2Connection::FOnTooManyPings OnTooManyPings = [WeakSelf]()
	{
		if (TSharedPtr<FNghttp2Transport> Self = WeakSelf.Pin())
		{
			Self->BackOffKeepAliveAfterTooManyPings();
		}
	};

	FGrpcConnectionPolicy AttemptPolicy = Policy;
	AttemptPolicy.MinConnectTimeoutSeconds = FMath::Max(Policy.MinConnectTimeoutSeconds, CurrentAttemptBackoff);
	AttemptPolicy.KeepAliveIntervalSeconds = KeepAliveIntervalSeconds;
	TSharedRef<FNghttp2Connection, ESPMode::ThreadSafe> Conn =
		FNghttp2Connection::Create(ByteTransport, Host, Port, Authority, Scheme, AttemptPolicy, MoveTemp(OnStateChanged), PumpHost, MoveTemp(OnTooManyPings), ConsecutiveFailedAttempts);
	Connections.Add(Conn);
	BroadcastConnectivityState(RefreshConnectivityState());
	return Conn;
}

void FNghttp2Transport::BackOffKeepAliveAfterTooManyPings()
{
	if (KeepAliveIntervalSeconds <= 0.0)
	{
		return; // keepalive disabled: the peer complained about other PINGs; nothing to back off
	}
	const double Previous = KeepAliveIntervalSeconds;
	// Double, capped at GrpcMaxKeepAliveBackoffIntervalSeconds; a configured interval above the cap is kept.
	KeepAliveIntervalSeconds = FMath::Max(Previous, FMath::Min(Previous * 2.0, GrpcMaxKeepAliveBackoffIntervalSeconds));
	if (KeepAliveIntervalSeconds > Previous)
	{
		UE_LOGF(LogGrpcNghttp2, Warning, "nghttp2 peer %ls sent GOAWAY too_many_pings: keepalive interval for new connections raised from %.1fs to %.1fs",
			*Authority, Previous, KeepAliveIntervalSeconds);
	}
	else
	{
		UE_LOGF(LogGrpcNghttp2, Verbose, "nghttp2 peer %ls sent GOAWAY too_many_pings: keepalive interval already at %.1fs",
			*Authority, KeepAliveIntervalSeconds);
	}
}

void FNghttp2Transport::BroadcastConnectivityState(EGrpcConnectivityState State)
{
	if (!bUseTransportThread)
	{
		ConnectivityStateChangedDelegate.Broadcast(State);
		return;
	}
	// Channel-level observers (FGrpcChannel::WaitForReady and its game-thread timeout) run on the game
	// thread, so they never race the transport thread. FIFO keeps the changes in order.
	TWeakPtr<FNghttp2Transport> WeakSelf = StaticCastSharedRef<FNghttp2Transport>(AsShared());
	GetGameThreadExecutionContext()->Post([WeakSelf, State]()
	{
		if (TSharedPtr<FNghttp2Transport> Self = WeakSelf.Pin())
		{
			Self->ConnectivityStateChangedDelegate.Broadcast(State);
		}
	});
}

bool FNghttp2Transport::Tick(float DeltaTime)
{
	LLM_SCOPE_BYTAG(GrpcCore);
	if (!bAuthorityPinned)
	{
		return true;
	}

	if (bReconnectPending)
	{
		ReconnectDelayRemaining -= DeltaTime;
		if (ReconnectDelayRemaining <= 0.0)
		{
			bReconnectPending = false;
			RemoveAndShutdownConnections([](const FNghttp2Connection& Conn) { return Conn.IsFailed(); });
			CreateConnection();
		}
	}
	else
	{
		bool bHasAccepting = false;
		bool bHasFailed = false;
		for (const TSharedRef<FNghttp2Connection, ESPMode::ThreadSafe>& Conn : Connections)
		{
			bHasAccepting |= Conn->IsAcceptingNewStreams();
			bHasFailed |= Conn->IsFailed();
		}
		if (bHasFailed && !bHasAccepting)
		{
			bReconnectPending = true;
			++ConsecutiveFailedAttempts;
			CurrentAttemptBackoff = NextReconnectBackoff;
			const double Jitter = FMath::Clamp(Policy.ReconnectBackoffJitter, 0.0, 1.0);
			ReconnectDelayRemaining = NextReconnectBackoff * FMath::FRandRange(1.0 - Jitter, 1.0 + Jitter);
			NextReconnectBackoff = FMath::Min(FMath::Max(Policy.InitialReconnectBackoffSeconds, NextReconnectBackoff * FMath::Max(1.0, Policy.ReconnectBackoffMultiplier)), Policy.MaxReconnectBackoffSeconds);
		}
		else if (bHasFailed && bHasAccepting)
		{
			// A healthy subchannel already serves the authority; discard dead ones without retrying.
			RemoveAndShutdownConnections([](const FNghttp2Connection& Conn) { return Conn.IsFailed(); });
		}
	}
	RefreshConnectivityState();

	// Transport thread: sleep until the reconnect backoff expires (connection pumps wake the loop when they fail;
	// a removed pump makes the loop run every pump again at once).
	FGrpcSocketInterest Interest;
	if (bReconnectPending)
	{
		Interest.WakeAfterSeconds = FMath::Max(0.0, ReconnectDelayRemaining);
	}
	PumpHost->SetPumpInterest(PumpHandle, Interest);
	return true;
}

void FNghttp2Transport::RemoveAndShutdownConnections(TFunctionRef<bool(const FNghttp2Connection&)> Pred)
{
	TArray<TSharedRef<FNghttp2Connection, ESPMode::ThreadSafe>, TInlineAllocator<4>> Removed;
	for (int32 Index = 0; Index < Connections.Num();)
	{
		if (Pred(*Connections[Index]))
		{
			Removed.Add(Connections[Index]);
			Connections.RemoveAt(Index);
		}
		else
		{
			++Index;
		}
	}
	// The pool is consistent again: Shutdown may re-enter (state change -> RefreshConnectivityState, or an
	// inline GameThread-mode broadcast whose handler starts a call).
	for (const TSharedRef<FNghttp2Connection, ESPMode::ThreadSafe>& Conn : Removed)
	{
		Conn->Shutdown();
	}
}

void FNghttp2Transport::ShutdownForTransportThreadStop()
{
	check(PumpHost->IsCurrent());
	bReconnectPending = false;
	TArray<TSharedRef<FNghttp2Connection, ESPMode::ThreadSafe>> Doomed = MoveTemp(Connections);
	Connections.Reset();
	// Out of the pool first (see RemoveAndShutdownConnections). TransportThread completions run inline here.
	for (const TSharedRef<FNghttp2Connection, ESPMode::ThreadSafe>& Conn : Doomed)
	{
		Conn->Shutdown(NGHTTP2_REFUSED_STREAM);
	}
	RefreshConnectivityState();
}

TSharedRef<FNghttp2Connection, ESPMode::ThreadSafe> FNghttp2Transport::AcquireConnectionForNewStream()
{
	// Reap terminal (idle-timeout / GOAWAY-drained) connections (Shutdown is idempotent).
	RemoveAndShutdownConnections([](const FNghttp2Connection& Conn) { return Conn.IsTerminal(); });
	RefreshConnectivityState();

	// Prefer an accepting connection that still has spare concurrent-stream capacity.
	TSharedPtr<FNghttp2Connection, ESPMode::ThreadSafe> LeastLoadedAccepting;
	TSharedPtr<FNghttp2Connection, ESPMode::ThreadSafe> FirstAccepting;
	int32 ActiveConnections = 0;
	for (const TSharedRef<FNghttp2Connection, ESPMode::ThreadSafe>& Conn : Connections)
	{
		if (!Conn->IsAcceptingNewStreams())
		{
			continue; // failed or draining: never route new streams here
		}
		++ActiveConnections;
		if (!FirstAccepting.IsValid())
		{
			FirstAccepting = Conn;
		}
		if (Conn->HasCapacity())
		{
			return Conn;
		}
		if (Conn->HasQueueCapacity() && (!LeastLoadedAccepting.IsValid() ||
			Conn->GetLoad() < LeastLoadedAccepting->GetLoad()))
		{
			LeastLoadedAccepting = Conn;
		}
	}

	// A failed last subchannel must respect backoff even when a call arrives before the next tick.
	if (ActiveConnections == 0)
	{
		// Copy the failed connection out first: Tick can mutate Connections (reap, reconnect), so neither a
		// reference into the array nor the loop may outlive it.
		TSharedPtr<FNghttp2Connection, ESPMode::ThreadSafe> Failed;
		for (const TSharedRef<FNghttp2Connection, ESPMode::ThreadSafe>& Conn : Connections)
		{
			if (Conn->IsFailed())
			{
				Failed = Conn;
				break;
			}
		}
		if (Failed.IsValid())
		{
			Tick(0.0f); // schedules the backoff (or, once it expired, reconnects)
			if (bReconnectPending && ReconnectDelayRemaining <= 0.0)
			{
				Tick(0.0f); // zero backoff: reconnect now rather than failing this call
			}
			if (bReconnectPending)
			{
				return Failed.ToSharedRef(); // during backoff, fail fast
			}
			// The reconnect already ran (the failed connection is gone): route to its replacement.
			for (const TSharedRef<FNghttp2Connection, ESPMode::ThreadSafe>& Conn : Connections)
			{
				if (Conn->IsAcceptingNewStreams())
				{
					return Conn;
				}
			}
		}
	}

	// No accepting-with-capacity connection. Grow the subchannel pool if allowed.
	const int32 MaxConnections = FMath::Max(1, Policy.MaxConnections);
	if (ActiveConnections < MaxConnections && !bReconnectPending)
	{
		return CreateConnection();
	}

	// Pool is at its cap: fall back to the least-loaded accepting connection (nghttp2 queues the stream
	// until capacity frees up). If every connection is draining, a fresh one is unavoidable.
	if (LeastLoadedAccepting.IsValid())
	{
		return LeastLoadedAccepting.ToSharedRef();
	}
	if (FirstAccepting.IsValid())
	{
		return FirstAccepting.ToSharedRef(); // queue is full: StartStream rejects without growing the pool
	}
	// During backoff, fail fast; WaitForReady can be used to wait for the replacement.
	if (bReconnectPending)
	{
		for (const TSharedRef<FNghttp2Connection, ESPMode::ThreadSafe>& Conn : Connections)
		{
			if (Conn->IsFailed())
			{
				return Conn;
			}
		}
	}
	return CreateConnection();
}

TSharedRef<IGrpcClientStream> FNghttp2Transport::StartStream(const FString& InAuthority, const FString& InScheme, const FString& Path, const FGrpcMetadata& RequestHeaders)
{
	return StartStream(InAuthority, InScheme, Path, RequestHeaders, EGrpcCompletionThread::GameThread);
}

TSharedRef<IGrpcClientStream> FNghttp2Transport::StartStream(const FString& InAuthority, const FString& InScheme, const FString& Path, const FGrpcMetadata& RequestHeaders, EGrpcCompletionThread CompletionThread)
{
	if (bUseTransportThread)
	{
		return FNghttp2StreamProxy::Start(StaticCastSharedRef<FNghttp2Transport>(AsShared()), PumpHost,
			GetCompletionContext(CompletionThread), InAuthority, InScheme, Path, RequestHeaders);
	}
	return StartStreamOnOwningThread(InAuthority, InScheme, Path, RequestHeaders);
}

TSharedRef<IGrpcExecutionContext> FNghttp2Transport::GetCompletionContext(EGrpcCompletionThread CompletionThread)
{
	if (CompletionThread == EGrpcCompletionThread::TransportThread && TransportContext.IsValid())
	{
		return TransportContext.ToSharedRef();
	}
	return GetGameThreadExecutionContext();
}

TSharedRef<FNghttp2Stream> FNghttp2Transport::StartStreamOnOwningThread(const FString& InAuthority, const FString& InScheme, const FString& Path, const FGrpcMetadata& RequestHeaders)
{
	checkf(!bUseTransportThread || PumpHost->IsCurrent(), TEXT("nghttp2 TransportThread mode: the real stream must be started on the transport thread"));
	LLM_SCOPE_BYTAG(GrpcCore);
	// Pin the authority/scheme on the first RPC, then parse Host/Port. A transport instance serves a
	// SINGLE authority (CONTRACT: strict connection reuse + multiplexing — never a connection per RPC),
	// so every subsequent StartStream must match the pinned authority/scheme.
	// A scheme that disagrees with the connection policy is a caller configuration error: fail this one
	// stream (closed exactly once, Unavailable) instead of crashing. Nothing is pinned or connected.
	if (!IsSchemeAllowedByPolicy(InScheme))
	{
		UE_LOGF(LogGrpcNghttp2, Error, "nghttp2 scheme '%ls' does not match the connection policy (bUsePlaintext=%d): failing the call. Set ConnectionPolicy.bUsePlaintext for http, or use https.", *InScheme, Policy.bUsePlaintext ? 1 : 0);
		TSharedRef<FNghttp2Stream> Rejected = MakeShared<FNghttp2Stream>(RequestHeaders);
		TUniqueFunction<void()> CloseTask = [Rejected]()
		{
			Rejected->OnStreamClosed(NGHTTP2_REFUSED_STREAM); // maps to Unavailable; idempotent
		};
		if (!PumpHost->TryPost(CloseTask))
		{
			// Pump stopped: nothing will run the task. Callers tolerate a stream closed inside StartStream.
			Rejected->OnStreamClosed(NGHTTP2_REFUSED_STREAM);
		}
		return Rejected;
	}
	if (!bAuthorityPinned)
	{
		Authority = InAuthority;
		Scheme = InScheme;
		ParseAuthority();
		bAuthorityPinned = true;
	}
	else
	{
		checkf(InAuthority == Authority, TEXT("nghttp2 transport authority mismatch: '%s' vs pinned '%s'"), *InAuthority, *Authority);
		ensureMsgf(InScheme == Scheme, TEXT("nghttp2 transport scheme mismatch: '%s' vs pinned '%s'"), *InScheme, *Scheme);
	}

	// Pick (or create) a connection that can accept this stream — normally the one reused connection,
	// or a fresh subchannel when the existing ones are full (pool growth) or draining (post-GOAWAY).
	return AcquireConnectionForNewStream()->StartStream(Path, RequestHeaders);
}

EGrpcConnectivityState FNghttp2Transport::GetConnectivityState() const
{
	if (bUseTransportThread)
	{
		// The pool lives on the transport thread; any thread reads the cached aggregate.
		return CachedConnectivityState.load(std::memory_order_acquire);
	}
	return ComputeConnectivityState();
}

EGrpcConnectivityState FNghttp2Transport::RefreshConnectivityState()
{
	const EGrpcConnectivityState State = ComputeConnectivityState();
	CachedConnectivityState.store(State, std::memory_order_release);
	return State;
}

EGrpcConnectivityState FNghttp2Transport::ComputeConnectivityState() const
{
	// Aggregate the pool: Ready if any subchannel is Ready, else Connecting, else TransientFailure.
	// A drained/idle-closed pool is Idle, since the transport will reconnect on the next call.
	if (Connections.Num() == 0)
	{
		return EGrpcConnectivityState::Idle;
	}
	bool bAnyConnecting = false;
	bool bAnyTransientFailure = false;
	for (const TSharedRef<FNghttp2Connection, ESPMode::ThreadSafe>& Conn : Connections)
	{
		const EGrpcConnectivityState S = Conn->GetConnectivityState();
		if (S == EGrpcConnectivityState::Ready)
		{
			return EGrpcConnectivityState::Ready;
		}
		bAnyConnecting |= (S == EGrpcConnectivityState::Connecting);
		bAnyTransientFailure |= (S == EGrpcConnectivityState::TransientFailure);
	}
	if (bAnyConnecting) { return EGrpcConnectivityState::Connecting; }
	if (bAnyTransientFailure) { return EGrpcConnectivityState::TransientFailure; }
	return EGrpcConnectivityState::Idle;
}

} // namespace UE::Grpc::Nghttp2
