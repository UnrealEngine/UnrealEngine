// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IoStoreProxy/ProxyServer.h"

#if PLATFORM_WINDOWS

#include "Containers/Deque.h"
#include "Containers/Map.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "HAL/CriticalSection.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HAL/Thread.h"
#include "Math/RandomStream.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"
#include "Templates/UniquePtr.h"

#include "Windows/AllowWindowsPlatformTypes.h"
#	include <winsock2.h>
#	include <ws2tcpip.h>
#include "Windows/HideWindowsPlatformTypes.h"

#include <atomic>
#include <cfloat>
#include <cstring>

namespace UE::IoStore::Proxy
{

namespace Private
{

/** Upper bound on every wait, so a kill request, Stop or a rule change is seen within this time. */
static constexpr int32 PollIntervalMs = 100;
static constexpr double HandshakeTimeoutSeconds = 5.0;

/** Shorter than the client's SOCKS timeout, so the client gets our error reply before it gives up. */
static constexpr double UpstreamConnectTimeoutSeconds = 2.0;

/** Per direction. With Lag on, throughput is capped at this size divided by the delay. */
static constexpr int32 MaxQueuedBytes = 4 << 20;

/** The bandwidth cap releases data in slices of at most this much time at the capped rate. */
static constexpr double BandwidthSliceSeconds = 0.020;

static constexpr int32 MaxEvents = 4096;

static constexpr uint8 SocksVersion = 5;
static constexpr uint8 SocksMethodNoAuth = 0x00;
static constexpr uint8 SocksMethodNoneAcceptable = 0xff;
static constexpr uint8 SocksCommandConnect = 0x01;
static constexpr uint8 SocksAddressIpv4 = 0x01;

enum class ESocksReply : uint8
{
	Succeeded = 0x00,
	GeneralFailure = 0x01,
	NotAllowed = 0x02,
	HostUnreachable = 0x04,
	ConnectionRefused = 0x05,
	CommandNotSupported = 0x07,
	AddressTypeNotSupported = 0x08,
};

enum class EWaitResult
{
	Ready = 0,
	TimedOut,
	Killed,
	Failed,
};

////////////////////////////////////////////////////////////////////////////////
template <typename EffectType>
static void ResolveEffect(
	const TProxyOverride<EffectType>* Specific,
	const FProxyTarget& SpecificTarget,
	const TProxyOverride<EffectType>* Base,
	TProxyOverride<EffectType>& OutEffect,
	FProxyTarget& OutSource)
{
	if (Specific && Specific->State != EProxyOverride::Inherit)
	{
		OutEffect = *Specific;
		OutSource = SpecificTarget;
		return;
	}

	OutSource = FProxyTarget::AllTraffic();
	if (Base && Base->State != EProxyOverride::Inherit)
	{
		OutEffect = *Base;
		return;
	}

	OutEffect = TProxyOverride<EffectType>();
	OutEffect.State = EProxyOverride::Off;
}

////////////////////////////////////////////////////////////////////////////////
/** Values only count while the effect is On, since callers may leave stale values in Off and Inherit. */
template <typename EffectType>
static int32 CountChange(const TProxyOverride<EffectType>* Old, const TProxyOverride<EffectType>* New)
{
	const EProxyOverride OldState = Old ? Old->State : EProxyOverride::Inherit;
	const EProxyOverride NewState = New ? New->State : EProxyOverride::Inherit;
	if (OldState != NewState)
	{
		return 1;
	}

	return (NewState == EProxyOverride::On && Old->Value != New->Value) ? 1 : 0;
}

////////////////////////////////////////////////////////////////////////////////
static int32 CountRuleChanges(const FProxyRule* Old, const FProxyRule* New)
{
	return CountChange(Old ? &Old->Lag : nullptr, New ? &New->Lag : nullptr)
		+ CountChange(Old ? &Old->Stall : nullptr, New ? &New->Stall : nullptr)
		+ CountChange(Old ? &Old->Bandwidth : nullptr, New ? &New->Bandwidth : nullptr)
		+ CountChange(Old ? &Old->Corruption : nullptr, New ? &New->Corruption : nullptr)
		+ CountChange(Old ? &Old->Block : nullptr, New ? &New->Block : nullptr);
}

////////////////////////////////////////////////////////////////////////////////
static const FProxyRule* FindRule(TConstArrayView<FProxyTargetRule> Rules, const FProxyTarget& Target)
{
	for (const FProxyTargetRule& TargetRule : Rules)
	{
		if (TargetRule.Target == Target)
		{
			return &TargetRule.Rule;
		}
	}

	return nullptr;
}

////////////////////////////////////////////////////////////////////////////////
/** The rule set, replaced as a whole. Connections notice a change through the generation. */
class FRuleTable
{
public:
	/** Returns the number of effects that changed. */
	int32 SetRules(TConstArrayView<FProxyTargetRule> NewRules)
	{
		FScopeLock ScopeLock(&Lock);

		int32 ChangeCount = 0;
		for (const FProxyTargetRule& NewRule : NewRules)
		{
			ChangeCount += CountRuleChanges(FindRule(Rules, NewRule.Target), &NewRule.Rule);
		}

		for (const FProxyTargetRule& OldRule : Rules)
		{
			if (!FindRule(NewRules, OldRule.Target))
			{
				ChangeCount += CountRuleChanges(&OldRule.Rule, nullptr);
			}
		}

		Rules = NewRules;
		Generation.fetch_add(1, std::memory_order_release);
		return ChangeCount;
	}

	uint32 GetGeneration() const
	{
		return Generation.load(std::memory_order_acquire);
	}

	FProxyEffectiveRule Resolve(const FProxyTarget& Target) const
	{
		FScopeLock ScopeLock(&Lock);

		const FProxyRule* Base = FindRule(Rules, FProxyTarget::AllTraffic());
		const FProxyRule* Specific = (Target.Kind == EProxyTargetKind::AllTraffic) ? nullptr : FindRule(Rules, Target);

		FProxyEffectiveRule Result;
		ResolveEffect(Specific ? &Specific->Lag : nullptr, Target, Base ? &Base->Lag : nullptr, Result.Rule.Lag, Result.LagSource);
		ResolveEffect(Specific ? &Specific->Stall : nullptr, Target, Base ? &Base->Stall : nullptr, Result.Rule.Stall, Result.StallSource);
		ResolveEffect(Specific ? &Specific->Bandwidth : nullptr, Target, Base ? &Base->Bandwidth : nullptr, Result.Rule.Bandwidth, Result.BandwidthSource);
		ResolveEffect(Specific ? &Specific->Corruption : nullptr, Target, Base ? &Base->Corruption : nullptr, Result.Rule.Corruption, Result.CorruptionSource);
		ResolveEffect(Specific ? &Specific->Block : nullptr, Target, Base ? &Base->Block : nullptr, Result.Rule.Block, Result.BlockSource);
		return Result;
	}

private:
	mutable FCriticalSection Lock;
	TArray<FProxyTargetRule> Rules;
	std::atomic<uint32> Generation = 1;
};

////////////////////////////////////////////////////////////////////////////////
/** State the server shares with its connection threads. Outlives every connection thread. */
struct FSharedState
{
	FRuleTable Rules;
	double StartTime = 0.0;

	mutable FCriticalSection Lock;
	TArray<FProxyEvent> Events;
	TMap<uint32, double> TargetLastSeen;

	double GetTimeSeconds() const
	{
		return FPlatformTime::Seconds() - StartTime;
	}

	void AddEvent(const FProxyEvent& Event)
	{
		FScopeLock ScopeLock(&Lock);
		if (Events.Num() >= MaxEvents)
		{
			Events.RemoveAt(0, Events.Num() - MaxEvents + 1, EAllowShrinking::No);
		}
		Events.Add(Event);
	}

	void MarkTargetSeen(uint32 Ip)
	{
		FScopeLock ScopeLock(&Lock);
		TargetLastSeen.Add(Ip, GetTimeSeconds());
	}
};

////////////////////////////////////////////////////////////////////////////////
struct FConnection
{
	FSharedState* Shared = nullptr;
	int32 Id = 0;
	uint32 SourceIp = 0;
	uint16 SourcePort = 0;
	double OpenTimeSeconds = 0.0;
	SOCKET ClientSocket = INVALID_SOCKET;
	std::atomic<uint32> DestinationIp = 0;
	std::atomic<uint16> DestinationPort = 0;
	std::atomic<EProxyConnectionState> State = EProxyConnectionState::Connecting;
	std::atomic<uint64> DownloadBytes = 0;
	std::atomic<uint64> UploadBytes = 0;
	std::atomic<EProxyEffect> EffectsInForce = EProxyEffect::None;
	std::atomic<EProxyEffect> ActiveEffects = EProxyEffect::None;
	std::atomic<uint32> StallRemainingMs = 0;
	std::atomic<bool> bKillRequested = false;
	std::atomic<bool> bFinished = false;
	FThread Thread;

	FProxyEvent MakeEvent(EProxyEventType Type) const
	{
		FProxyEvent Event;
		Event.Type = Type;
		Event.TimeSeconds = Shared->GetTimeSeconds();
		Event.ConnectionId = Id;
		Event.SourceIp = SourceIp;
		Event.DestinationIp = DestinationIp.load(std::memory_order_relaxed);
		Event.DestinationPort = DestinationPort.load(std::memory_order_relaxed);
		Event.DownloadBytes = DownloadBytes.load(std::memory_order_relaxed);
		Event.UploadBytes = UploadBytes.load(std::memory_order_relaxed);
		return Event;
	}
};

////////////////////////////////////////////////////////////////////////////////
static bool SetNonBlocking(SOCKET Socket)
{
	u_long NonBlocking = 1;
	return ioctlsocket(Socket, FIONBIO, &NonBlocking) == 0;
}

////////////////////////////////////////////////////////////////////////////////
static bool IsWouldBlock()
{
	return WSAGetLastError() == WSAEWOULDBLOCK;
}

////////////////////////////////////////////////////////////////////////////////
/** The client disables Nagle on its sockets, so the proxy must not add Nagle delays either. */
static void SetNoDelay(SOCKET Socket)
{
	const int32 Yes = 1;
	setsockopt(Socket, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&Yes), sizeof(Yes));
}

////////////////////////////////////////////////////////////////////////////////
/** Makes the next closesocket send RST instead of FIN. */
static void SetResetOnClose(SOCKET Socket)
{
	const linger Linger = { 1, 0 };
	setsockopt(Socket, SOL_SOCKET, SO_LINGER, reinterpret_cast<const char*>(&Linger), sizeof(Linger));
}

////////////////////////////////////////////////////////////////////////////////
/** A ready result can also mean an error or hang-up. The next recv or send reports which. */
static EWaitResult WaitForSocket(SOCKET Socket, SHORT Events, double Deadline, const std::atomic<bool>& bKillRequested)
{
	while (true)
	{
		if (bKillRequested.load(std::memory_order_relaxed))
		{
			return EWaitResult::Killed;
		}

		const double RemainingSeconds = Deadline - FPlatformTime::Seconds();
		if (RemainingSeconds <= 0.0)
		{
			return EWaitResult::TimedOut;
		}

		const int32 TimeoutMs = FMath::Clamp(static_cast<int32>(RemainingSeconds * 1000.0) + 1, 1, PollIntervalMs);
		pollfd Poll = { Socket, Events, 0 };
		const int32 Result = WSAPoll(&Poll, 1, TimeoutMs);
		if (Result < 0)
		{
			return EWaitResult::Failed;
		}

		if (Result > 0)
		{
			return EWaitResult::Ready;
		}
	}
}

////////////////////////////////////////////////////////////////////////////////
static bool RecvExact(SOCKET Socket, uint8* Dest, int32 Size, double Deadline, const std::atomic<bool>& bKillRequested)
{
	for (int32 Received = 0; Received < Size;)
	{
		const int32 Result = recv(Socket, reinterpret_cast<char*>(Dest + Received), Size - Received, 0);
		if (Result > 0)
		{
			Received += Result;
			continue;
		}

		if (Result == 0 || !IsWouldBlock())
		{
			return false;
		}

		if (WaitForSocket(Socket, POLLIN, Deadline, bKillRequested) != EWaitResult::Ready)
		{
			return false;
		}
	}

	return true;
}

////////////////////////////////////////////////////////////////////////////////
static bool SendAll(SOCKET Socket, const uint8* Data, int32 Size, double Deadline, const std::atomic<bool>& bKillRequested)
{
	for (int32 Sent = 0; Sent < Size;)
	{
		const int32 Result = send(Socket, reinterpret_cast<const char*>(Data + Sent), Size - Sent, 0);
		if (Result > 0)
		{
			Sent += Result;
			continue;
		}

		if (Result == 0 || !IsWouldBlock())
		{
			return false;
		}

		if (WaitForSocket(Socket, POLLOUT, Deadline, bKillRequested) != EWaitResult::Ready)
		{
			return false;
		}
	}

	return true;
}

////////////////////////////////////////////////////////////////////////////////
static bool SendReply(FConnection& Connection, ESocksReply Reply)
{
	/** VER, REP, RSV, ATYP, then a zero IPv4 bound address and port. */
	const uint8 Message[10] = { SocksVersion, static_cast<uint8>(Reply), 0, SocksAddressIpv4 };
	const double Deadline = FPlatformTime::Seconds() + HandshakeTimeoutSeconds;
	return SendAll(Connection.ClientSocket, Message, sizeof(Message), Deadline, Connection.bKillRequested);
}

////////////////////////////////////////////////////////////////////////////////
static bool ReadGreeting(FConnection& Connection, double Deadline)
{
	uint8 Header[2];
	if (!RecvExact(Connection.ClientSocket, Header, sizeof(Header), Deadline, Connection.bKillRequested))
	{
		return false;
	}

	if (Header[0] != SocksVersion)
	{
		return false;
	}

	uint8 Methods[255];
	const int32 MethodCount = Header[1];
	if (!RecvExact(Connection.ClientSocket, Methods, MethodCount, Deadline, Connection.bKillRequested))
	{
		return false;
	}

	bool bNoAuthOffered = false;
	for (int32 MethodIndex = 0; MethodIndex < MethodCount; ++MethodIndex)
	{
		bNoAuthOffered |= (Methods[MethodIndex] == SocksMethodNoAuth);
	}

	const uint8 Choice[2] = { SocksVersion, bNoAuthOffered ? SocksMethodNoAuth : SocksMethodNoneAcceptable };
	if (!SendAll(Connection.ClientSocket, Choice, sizeof(Choice), Deadline, Connection.bKillRequested))
	{
		return false;
	}

	return bNoAuthOffered;
}

////////////////////////////////////////////////////////////////////////////////
static bool ReadConnectRequest(FConnection& Connection, double Deadline, uint32& OutIp, uint16& OutPort)
{
	/** VER, CMD, RSV, ATYP */
	uint8 Header[4];
	if (!RecvExact(Connection.ClientSocket, Header, sizeof(Header), Deadline, Connection.bKillRequested))
	{
		return false;
	}

	if (Header[0] != SocksVersion)
	{
		return false;
	}

	if (Header[1] != SocksCommandConnect)
	{
		SendReply(Connection, ESocksReply::CommandNotSupported);
		return false;
	}

	if (Header[3] != SocksAddressIpv4)
	{
		SendReply(Connection, ESocksReply::AddressTypeNotSupported);
		return false;
	}

	uint8 Address[6];
	if (!RecvExact(Connection.ClientSocket, Address, sizeof(Address), Deadline, Connection.bKillRequested))
	{
		return false;
	}

	std::memcpy(&OutIp, Address, sizeof(OutIp));
	std::memcpy(&OutPort, Address + 4, sizeof(OutPort));
	return true;
}

////////////////////////////////////////////////////////////////////////////////
static ESocksReply GetReplyForConnectError(int32 Error)
{
	return (Error == WSAECONNREFUSED) ? ESocksReply::ConnectionRefused : ESocksReply::HostUnreachable;
}

////////////////////////////////////////////////////////////////////////////////
/** Ip and Port are in network byte order. */
static ESocksReply ConnectUpstream(FConnection& Connection, uint32 Ip, uint16 Port, SOCKET& OutSocket)
{
	SOCKET Remote = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if (Remote == INVALID_SOCKET)
	{
		return ESocksReply::GeneralFailure;
	}

	bool bConnected = false;
	ON_SCOPE_EXIT
	{
		if (!bConnected)
		{
			closesocket(Remote);
		}
	};

	if (!SetNonBlocking(Remote))
	{
		return ESocksReply::GeneralFailure;
	}
	SetNoDelay(Remote);

	sockaddr_in Addr = {};
	Addr.sin_family = AF_INET;
	Addr.sin_addr.s_addr = Ip;
	Addr.sin_port = Port;
	if (connect(Remote, reinterpret_cast<const sockaddr*>(&Addr), sizeof(Addr)) != 0)
	{
		const int32 Error = WSAGetLastError();
		if (Error != WSAEWOULDBLOCK)
		{
			return GetReplyForConnectError(Error);
		}
	}

	const double Deadline = FPlatformTime::Seconds() + UpstreamConnectTimeoutSeconds;
	switch (WaitForSocket(Remote, POLLOUT, Deadline, Connection.bKillRequested))
	{
	case EWaitResult::Ready:
		break;

	case EWaitResult::TimedOut:
		return ESocksReply::HostUnreachable;

	default:
		return ESocksReply::GeneralFailure;
	}

	int32 SocketError = 0;
	int32 SocketErrorSize = sizeof(SocketError);
	if (getsockopt(Remote, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&SocketError), &SocketErrorSize) != 0)
	{
		return ESocksReply::GeneralFailure;
	}

	if (SocketError != 0)
	{
		return GetReplyForConnectError(SocketError);
	}

	bConnected = true;
	OutSocket = Remote;
	return ESocksReply::Succeeded;
}

////////////////////////////////////////////////////////////////////////////////
/** Random time with an exponential distribution, so events are independent of each other. */
static double GetRandomInterval(FRandomStream& Random, double MeanSeconds)
{
	return -MeanSeconds * FMath::Loge(1.0 - static_cast<double>(Random.GetFraction()));
}

////////////////////////////////////////////////////////////////////////////////
/** One direction's share of an effective rule. A zero field means the effect is off. */
struct FDirectionEffects
{
	uint32 LagMs = 0;
	float StallPercent = 0.0f;
	uint32 StallDurationMs = 0;
	uint32 BandwidthBytesPerSecond = 0;
	float CorruptionPercentPerSecond = 0.0f;

	bool operator==(const FDirectionEffects& Other) const = default;
};

////////////////////////////////////////////////////////////////////////////////
static bool IsBlockOn(const FProxyRule& Rule)
{
	return Rule.Block.State == EProxyOverride::On;
}

////////////////////////////////////////////////////////////////////////////////
static FDirectionEffects GetDirectionEffects(const FProxyRule& Rule, bool bDownload)
{
	FDirectionEffects Effects;

	const FLagEffect& Lag = Rule.Lag.Value;
	if (Rule.Lag.State == EProxyOverride::On && (bDownload ? Lag.bDownload : Lag.bUpload))
	{
		Effects.LagMs = Lag.DelayMs;
	}

	const FStallEffect& Stall = Rule.Stall.Value;
	if (Rule.Stall.State == EProxyOverride::On && (bDownload ? Stall.bDownload : Stall.bUpload) && Stall.PercentOfTime > 0.0f)
	{
		Effects.StallPercent = FMath::Min(Stall.PercentOfTime, 100.0f);
		Effects.StallDurationMs = Stall.DurationMs;
	}

	const FBandwidthEffect& Bandwidth = Rule.Bandwidth.Value;
	if (Rule.Bandwidth.State == EProxyOverride::On && (bDownload ? Bandwidth.bDownload : Bandwidth.bUpload))
	{
		Effects.BandwidthBytesPerSecond = FMath::Min(Bandwidth.KiBPerSecond, MAX_uint32 >> 10) << 10;
	}

	const FCorruptionEffect& Corruption = Rule.Corruption.Value;
	if (Rule.Corruption.State == EProxyOverride::On && (bDownload ? Corruption.bDownload : Corruption.bUpload))
	{
		Effects.CorruptionPercentPerSecond = FMath::Max(Corruption.PercentPerSecond, 0.0f);
	}

	return Effects;
}

////////////////////////////////////////////////////////////////////////////////
static EProxyEffect GetEffectsInForce(const FProxyRule& Rule)
{
	const FDirectionEffects Download = GetDirectionEffects(Rule, true);
	const FDirectionEffects Upload = GetDirectionEffects(Rule, false);

	EProxyEffect Effects = EProxyEffect::None;
	Effects |= (Download.LagMs | Upload.LagMs) ? EProxyEffect::Lag : EProxyEffect::None;
	Effects |= (Download.StallPercent > 0.0f || Upload.StallPercent > 0.0f) ? EProxyEffect::Stall : EProxyEffect::None;
	Effects |= (Download.BandwidthBytesPerSecond | Upload.BandwidthBytesPerSecond) ? EProxyEffect::Bandwidth : EProxyEffect::None;
	Effects |= (Download.CorruptionPercentPerSecond > 0.0f || Upload.CorruptionPercentPerSecond > 0.0f) ? EProxyEffect::Corruption : EProxyEffect::None;
	Effects |= IsBlockOn(Rule) ? EProxyEffect::Block : EProxyEffect::None;
	return Effects;
}

////////////////////////////////////////////////////////////////////////////////
/**
 * One direction of a relayed connection: reads from Source into a bounded queue and
 * writes the queue to Destination. When the queue is full Source is not read, so the
 * far side gets TCP backpressure instead of the proxy buffering without limit.
 *
 * Effects run in this order: corruption as data arrives, then lag, stall and the
 * bandwidth cap as data is released.
 */
class FRelayDirection
{
public:
	FRelayDirection(SOCKET InSource, SOCKET InDestination, std::atomic<uint64>& InByteCounter, FRandomStream& InRandom)
		: Source(InSource)
		, Destination(InDestination)
		, ByteCounter(InByteCounter)
		, Random(InRandom)
	{
	}

	/** Queues data that arrived before the relay started, such as a ClientHello held during a black hole. */
	void Prefill(TArray<uint8>&& Data, double Now)
	{
		if (Data.Num() > 0)
		{
			QueuedBytes += Data.Num();
			FChunk& Chunk = Queue.EmplaceLast();
			Chunk.Data = MoveTemp(Data);
			Chunk.ArrivalTime = Now;
		}
	}

	void SetEffects(const FDirectionEffects& NewEffects, double Now)
	{
		const FDirectionEffects OldEffects = Effects;
		Effects = NewEffects;

		if (NewEffects.StallPercent != OldEffects.StallPercent || NewEffects.StallDurationMs != OldEffects.StallDurationMs)
		{
			StallEndTime = 0.0;
			NextStallTime = Now + GetStallGapSeconds();
		}

		if (NewEffects.CorruptionPercentPerSecond != OldEffects.CorruptionPercentPerSecond)
		{
			NextCorruptionTime = Now + GetCorruptionIntervalSeconds();
		}

		if (NewEffects.BandwidthBytesPerSecond != OldEffects.BandwidthBytesPerSecond)
		{
			Tokens = GetBucketSize();
			LastRefillTime = Now;
		}
	}

	bool CanRead() const
	{
		return !bSourceClosed && QueuedBytes < MaxQueuedBytes;
	}

	bool IsWriteBlocked() const
	{
		return bWriteBlocked;
	}

	/** Source has closed. Queued bytes are still being sent. */
	bool IsFlushing() const
	{
		return bSourceClosed && !bDestinationShutdown;
	}

	bool IsDone() const
	{
		return bDestinationShutdown;
	}

	/** When an effect holds data, the time it will next release some. DBL_MAX otherwise. */
	double GetWakeTime() const
	{
		return WakeTime;
	}

	/** The effects that held data in the last Write. */
	EProxyEffect GetActiveEffects() const
	{
		return ActiveEffects;
	}

	double GetStallEndTime() const
	{
		return StallEndTime;
	}

	/** Reads until Source would block, closes, or the queue is full. Returns false on a socket error. */
	bool Read(double Now)
	{
		while (CanRead())
		{
			const int32 Result = recv(Source, reinterpret_cast<char*>(ReadBuffer), sizeof(ReadBuffer), 0);
			if (Result > 0)
			{
				FChunk& Chunk = Queue.EmplaceLast();
				Chunk.Data.Append(ReadBuffer, Result);
				Chunk.ArrivalTime = Now;
				QueuedBytes += Result;
				MaybeCorrupt(Chunk.Data, Now);
				continue;
			}

			if (Result == 0)
			{
				bSourceClosed = true;
				return true;
			}

			return IsWouldBlock();
		}

		return true;
	}

	/**
	 * Sends the queued bytes the effects allow, until Destination would block or the queue
	 * is empty. Once Source has closed and the queue is flushed, shuts down Destination's
	 * send side so the close reaches the far end. Returns false on a socket error.
	 */
	bool Write(double Now)
	{
		bWriteBlocked = false;
		WakeTime = DBL_MAX;
		ActiveEffects = EProxyEffect::None;

		while (!Queue.IsEmpty())
		{
			FChunk& Chunk = Queue.First();

			const double ReleaseTime = Chunk.ArrivalTime + Effects.LagMs / 1000.0;
			if (ReleaseTime > Now)
			{
				WakeTime = ReleaseTime;
				ActiveEffects |= EProxyEffect::Lag;
				return true;
			}

			if (IsStalled(Now))
			{
				WakeTime = (Effects.StallPercent >= 100.0f) ? DBL_MAX : StallEndTime;
				ActiveEffects |= EProxyEffect::Stall;
				return true;
			}

			int32 Allowed = Chunk.Data.Num() - Chunk.SentBytes;
			if (Effects.BandwidthBytesPerSecond > 0)
			{
				RefillTokens(Now);
				const double Needed = FMath::Min(static_cast<double>(Allowed), GetBucketSize());
				if (Tokens < Needed)
				{
					WakeTime = Now + (Needed - Tokens) / Effects.BandwidthBytesPerSecond;
					ActiveEffects |= EProxyEffect::Bandwidth;
					return true;
				}
				Allowed = FMath::Min(Allowed, static_cast<int32>(Tokens));
			}

			const int32 Result = send(Destination, reinterpret_cast<const char*>(Chunk.Data.GetData() + Chunk.SentBytes), Allowed, 0);
			if (Result > 0)
			{
				Chunk.SentBytes += Result;
				QueuedBytes -= Result;
				Tokens -= Result;
				ByteCounter.fetch_add(Result, std::memory_order_relaxed);
				if (Chunk.SentBytes == Chunk.Data.Num())
				{
					Queue.PopFirst();
				}
				continue;
			}

			if (Result < 0 && IsWouldBlock())
			{
				bWriteBlocked = true;
				return true;
			}

			return false;
		}

		if (bSourceClosed && !bDestinationShutdown)
		{
			shutdown(Destination, SD_SEND);
			bDestinationShutdown = true;
		}

		return true;
	}

private:
	struct FChunk
	{
		TArray<uint8> Data;
		int32 SentBytes = 0;
		double ArrivalTime = 0.0;
	};

	/** Mean gap between stalls, so that stalls of DurationMs cover StallPercent of the time. */
	double GetStallGapSeconds()
	{
		if (Effects.StallPercent <= 0.0f || Effects.StallPercent >= 100.0f)
		{
			return 0.0;
		}

		const double Fraction = Effects.StallPercent / 100.0;
		const double MeanGap = (Effects.StallDurationMs / 1000.0) * (1.0 - Fraction) / Fraction;
		return GetRandomInterval(Random, MeanGap);
	}

	/**
	 * Flips come at random times at the rate where a second has a CorruptionPercentPerSecond chance of at least one.
	 * At 100% every read is corrupted.
	 */
	double GetCorruptionIntervalSeconds()
	{
		if (Effects.CorruptionPercentPerSecond <= 0.0f || Effects.CorruptionPercentPerSecond >= 100.0f)
		{
			return 0.0;
		}

		const double FlipsPerSecond = -FMath::Loge(1.0 - Effects.CorruptionPercentPerSecond / 100.0);
		return GetRandomInterval(Random, 1.0 / FlipsPerSecond);
	}

	/** A stall whose start time passed while no data was waiting starts with the next data. */
	bool IsStalled(double Now)
	{
		if (Effects.StallPercent <= 0.0f)
		{
			return false;
		}

		if (Effects.StallPercent >= 100.0f)
		{
			return true;
		}

		if (Now < StallEndTime)
		{
			return true;
		}

		if (Now >= NextStallTime)
		{
			StallEndTime = Now + Effects.StallDurationMs / 1000.0;
			NextStallTime = StallEndTime + GetStallGapSeconds();
			return Now < StallEndTime;
		}

		return false;
	}

	void MaybeCorrupt(TArray<uint8>& Data, double Now)
	{
		if (Effects.CorruptionPercentPerSecond <= 0.0f || Now < NextCorruptionTime)
		{
			return;
		}

		const int32 ByteIndex = Random.RandRange(0, Data.Num() - 1);
		Data[ByteIndex] ^= static_cast<uint8>(Random.RandRange(1, 255));
		NextCorruptionTime = Now + GetCorruptionIntervalSeconds();
	}

	double GetBucketSize() const
	{
		return FMath::Max(Effects.BandwidthBytesPerSecond * BandwidthSliceSeconds, 1.0);
	}

	void RefillTokens(double Now)
	{
		Tokens = FMath::Min(GetBucketSize(), Tokens + (Now - LastRefillTime) * Effects.BandwidthBytesPerSecond);
		LastRefillTime = Now;
	}

	SOCKET Source;
	SOCKET Destination;
	std::atomic<uint64>& ByteCounter;
	FRandomStream& Random;
	TDeque<FChunk> Queue;
	int32 QueuedBytes = 0;
	bool bSourceClosed = false;
	bool bDestinationShutdown = false;
	bool bWriteBlocked = false;

	FDirectionEffects Effects;
	double WakeTime = DBL_MAX;
	EProxyEffect ActiveEffects = EProxyEffect::None;
	double NextStallTime = 0.0;
	double StallEndTime = 0.0;
	double NextCorruptionTime = 0.0;
	double Tokens = 0.0;
	double LastRefillTime = 0.0;

	uint8 ReadBuffer[64 << 10];
};

////////////////////////////////////////////////////////////////////////////////
/** Re-reads the rule for this connection's destination when the rule set has changed. */
class FConnectionRule
{
public:
	explicit FConnectionRule(FConnection& InConnection)
		: Connection(InConnection)
	{
	}

	/** Returns true when the rule was re-read. */
	bool Update()
	{
		const uint32 CurrentGeneration = Connection.Shared->Rules.GetGeneration();
		if (CurrentGeneration == Generation)
		{
			return false;
		}

		Generation = CurrentGeneration;
		const FProxyTarget Target = FProxyTarget::ForIp(Connection.DestinationIp.load(std::memory_order_relaxed));
		Rule = Connection.Shared->Rules.Resolve(Target).Rule;
		Connection.EffectsInForce.store(GetEffectsInForce(Rule), std::memory_order_relaxed);
		return true;
	}

	const FProxyRule& Get() const
	{
		return Rule;
	}

private:
	FConnection& Connection;
	FProxyRule Rule;
	uint32 Generation = 0;
};

////////////////////////////////////////////////////////////////////////////////
static void Relay(FConnection& Connection, FConnectionRule& Rule, SOCKET Remote, TArray<uint8>&& HeldUpload)
{
	const SOCKET Client = Connection.ClientSocket;
	FRandomStream Random(static_cast<int32>(static_cast<uint32>(FPlatformTime::Cycles64()) ^ (static_cast<uint32>(Connection.Id) * 2654435761u)));
	TUniquePtr<FRelayDirection> Upload = MakeUnique<FRelayDirection>(Client, Remote, Connection.UploadBytes, Random);
	TUniquePtr<FRelayDirection> Download = MakeUnique<FRelayDirection>(Remote, Client, Connection.DownloadBytes, Random);

	const double StartTime = FPlatformTime::Seconds();
	Upload->Prefill(MoveTemp(HeldUpload), StartTime);
	Upload->SetEffects(GetDirectionEffects(Rule.Get(), false), StartTime);
	Download->SetEffects(GetDirectionEffects(Rule.Get(), true), StartTime);

	while (!Connection.bKillRequested.load(std::memory_order_relaxed))
	{
		const double Now = FPlatformTime::Seconds();
		if (Rule.Update())
		{
			Upload->SetEffects(GetDirectionEffects(Rule.Get(), false), Now);
			Download->SetEffects(GetDirectionEffects(Rule.Get(), true), Now);
		}

		if (IsBlockOn(Rule.Get()))
		{
			if (Rule.Get().Block.Value.Mode == EProxyBlockMode::Refuse)
			{
				SetResetOnClose(Client);
				SetResetOnClose(Remote);
				return;
			}

			Connection.ActiveEffects.store(EProxyEffect::Block, std::memory_order_relaxed);
			FPlatformProcess::SleepNoStats(PollIntervalMs / 1000.0f);
			continue;
		}

		if (Upload->IsDone() && Download->IsDone())
		{
			return;
		}

		if (Upload->IsFlushing() || Download->IsFlushing() || Upload->IsDone() || Download->IsDone())
		{
			Connection.State.store(EProxyConnectionState::Closing, std::memory_order_relaxed);
		}

		const double WakeTime = FMath::Min(Upload->GetWakeTime(), Download->GetWakeTime());
		/** Clamped as a double because WakeTime is DBL_MAX when nothing is held, which does not fit in an int32. */
		const int32 TimeoutMs = static_cast<int32>(FMath::Clamp((WakeTime - Now) * 1000.0 + 1.0, 0.0, static_cast<double>(PollIntervalMs)));

		/**
		 * A socket with nothing to wait for is left out of the poll. A socket whose peer
		 * has closed always reports POLLHUP, which would otherwise spin this loop.
		 */
		pollfd Polls[2];
		int32 PollCount = 0;
		const SHORT ClientEvents = (Upload->CanRead() ? POLLIN : 0) | (Download->IsWriteBlocked() ? POLLOUT : 0);
		if (ClientEvents != 0)
		{
			Polls[PollCount++] = { Client, ClientEvents, 0 };
		}

		const SHORT RemoteEvents = (Download->CanRead() ? POLLIN : 0) | (Upload->IsWriteBlocked() ? POLLOUT : 0);
		if (RemoteEvents != 0)
		{
			Polls[PollCount++] = { Remote, RemoteEvents, 0 };
		}

		if (PollCount == 0)
		{
			FPlatformProcess::SleepNoStats(static_cast<float>(TimeoutMs) / 1000.0f);
		}
		else if (WSAPoll(Polls, PollCount, TimeoutMs) < 0)
		{
			return;
		}

		const double IoTime = FPlatformTime::Seconds();
		if (!Upload->Read(IoTime) || !Download->Read(IoTime) || !Upload->Write(IoTime) || !Download->Write(IoTime))
		{
			return;
		}

		Connection.ActiveEffects.store(Upload->GetActiveEffects() | Download->GetActiveEffects(), std::memory_order_relaxed);
		const double StallEndTime = FMath::Max(Upload->GetStallEndTime(), Download->GetStallEndTime());
		const double StallRemainingMs = FMath::Max((StallEndTime - IoTime) * 1000.0, 0.0);
		Connection.StallRemainingMs.store(static_cast<uint32>(StallRemainingMs), std::memory_order_relaxed);
	}
}

////////////////////////////////////////////////////////////////////////////////
/**
 * Holds a black-holed connection without contacting the destination, keeping what the
 * client sends (for https, the ClientHello). Returns true when the block ends and the
 * connection should go upstream with HeldUpload. Returns false when the client closes,
 * the connection is killed, or the block turns into Refuse.
 */
static bool HoldWhileBlackHoled(FConnection& Connection, FConnectionRule& Rule, TArray<uint8>& HeldUpload)
{
	const SOCKET Client = Connection.ClientSocket;
	Connection.ActiveEffects.store(EProxyEffect::Block, std::memory_order_relaxed);

	uint8 ReadBuffer[4096];
	while (!Connection.bKillRequested.load(std::memory_order_relaxed))
	{
		Rule.Update();
		if (!IsBlockOn(Rule.Get()))
		{
			Connection.ActiveEffects.store(EProxyEffect::None, std::memory_order_relaxed);
			return true;
		}

		if (Rule.Get().Block.Value.Mode == EProxyBlockMode::Refuse)
		{
			SetResetOnClose(Client);
			return false;
		}

		if (HeldUpload.Num() >= MaxQueuedBytes)
		{
			FPlatformProcess::SleepNoStats(PollIntervalMs / 1000.0f);
			continue;
		}

		pollfd Poll = { Client, POLLIN, 0 };
		if (WSAPoll(&Poll, 1, PollIntervalMs) < 0)
		{
			return false;
		}

		const int32 Result = recv(Client, reinterpret_cast<char*>(ReadBuffer), sizeof(ReadBuffer), 0);
		if (Result > 0)
		{
			HeldUpload.Append(ReadBuffer, Result);
			continue;
		}

		if (Result == 0 || !IsWouldBlock())
		{
			return false;
		}
	}

	return false;
}

////////////////////////////////////////////////////////////////////////////////
static void RunConnection(FConnection& Connection)
{
	FSharedState& Shared = *Connection.Shared;
	bool bReportClose = false;
	ON_SCOPE_EXIT
	{
		closesocket(Connection.ClientSocket);
		if (bReportClose)
		{
			Shared.MarkTargetSeen(Connection.DestinationIp.load(std::memory_order_relaxed));
			Shared.AddEvent(Connection.MakeEvent(EProxyEventType::Closed));
		}
		Connection.bFinished.store(true, std::memory_order_release);
	};

	if (!SetNonBlocking(Connection.ClientSocket))
	{
		return;
	}
	SetNoDelay(Connection.ClientSocket);

	const double HandshakeDeadline = FPlatformTime::Seconds() + HandshakeTimeoutSeconds;
	if (!ReadGreeting(Connection, HandshakeDeadline))
	{
		return;
	}

	uint32 Ip = 0;
	uint16 Port = 0;
	if (!ReadConnectRequest(Connection, HandshakeDeadline, Ip, Port))
	{
		return;
	}
	Connection.DestinationIp.store(Ip, std::memory_order_relaxed);
	Connection.DestinationPort.store(ntohs(Port), std::memory_order_relaxed);
	Shared.MarkTargetSeen(Ip);

	FConnectionRule Rule(Connection);
	Rule.Update();

	TArray<uint8> HeldUpload;
	bool bReplied = false;
	if (IsBlockOn(Rule.Get()))
	{
		if (Rule.Get().Block.Value.Mode == EProxyBlockMode::Refuse)
		{
			SendReply(Connection, ESocksReply::NotAllowed);
			Shared.AddEvent(Connection.MakeEvent(EProxyEventType::Refused));
			return;
		}

		if (!SendReply(Connection, ESocksReply::Succeeded))
		{
			return;
		}

		bReplied = true;
		bReportClose = true;
		Connection.State.store(EProxyConnectionState::Open, std::memory_order_relaxed);
		Shared.AddEvent(Connection.MakeEvent(EProxyEventType::BlackHoled));

		if (!HoldWhileBlackHoled(Connection, Rule, HeldUpload))
		{
			return;
		}
	}

	SOCKET Remote = INVALID_SOCKET;
	const ESocksReply Reply = ConnectUpstream(Connection, Ip, Port, Remote);
	ON_SCOPE_EXIT
	{
		if (Remote != INVALID_SOCKET)
		{
			closesocket(Remote);
		}
	};

	/** After a black hole the client already has a success reply, so a failed connect can only close. */
	if (!bReplied && !SendReply(Connection, Reply))
	{
		return;
	}

	if (Reply != ESocksReply::Succeeded)
	{
		return;
	}

	bReportClose = true;
	Connection.State.store(EProxyConnectionState::Open, std::memory_order_relaxed);
	Shared.AddEvent(Connection.MakeEvent(EProxyEventType::Opened));
	Relay(Connection, Rule, Remote, MoveTemp(HeldUpload));
}

} // namespace Private

////////////////////////////////////////////////////////////////////////////////
class FProxyServer::FImpl
{
public:
	FImpl();
	~FImpl();

	FIoStatus Start(const FProxyConfig& Config);
	void Stop();
	void SetRules(TConstArrayView<FProxyTargetRule> Rules);
	FProxySnapshot GetSnapshot() const;
	void DrainEvents(TArray<FProxyEvent>& OutEvents);
	FProxyEffectiveRule GetEffectiveRule(const FProxyTarget& Target) const;

private:
	void ListenerThreadMain();
	void AcceptConnection();
	void ReapFinishedConnections();
	void CloseAllConnections();

	Private::FSharedState Shared;

	mutable FCriticalSection Lock;
	TArray<TUniquePtr<Private::FConnection>> Connections;
	int32 TotalConnections = 0;
	uint64 ClosedDownloadBytes = 0;
	uint64 ClosedUploadBytes = 0;

	FThread ListenerThread;
	std::atomic<bool> bStopRequested = false;
	SOCKET ListenSocket = INVALID_SOCKET;
	bool bWinsockStarted = false;
};

////////////////////////////////////////////////////////////////////////////////
FProxyServer::FImpl::FImpl()
{
	Shared.StartTime = FPlatformTime::Seconds();
}

////////////////////////////////////////////////////////////////////////////////
FProxyServer::FImpl::~FImpl()
{
	Stop();
}

////////////////////////////////////////////////////////////////////////////////
FIoStatus FProxyServer::FImpl::Start(const FProxyConfig& Config)
{
	if (bWinsockStarted)
	{
		return FIoStatus(EIoErrorCode::Unknown, TEXTVIEW("Proxy is already running"));
	}

	WSADATA WsaData;
	if (WSAStartup(MAKEWORD(2, 2), &WsaData) != 0)
	{
		return FIoStatus(EIoErrorCode::Unknown, TEXTVIEW("WSAStartup failed"));
	}
	bWinsockStarted = true;

	ListenSocket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if (ListenSocket == INVALID_SOCKET)
	{
		const int32 Error = WSAGetLastError();
		Stop();
		return FIoStatus(EIoErrorCode::Unknown, static_cast<uint32>(Error), TEXTVIEW("Failed to create the listen socket"));
	}

	/** Without this a second proxy on Windows could bind the same port and steal connections. */
	int32 Exclusive = 1;
	setsockopt(ListenSocket, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&Exclusive), sizeof(Exclusive));

	sockaddr_in Addr = {};
	Addr.sin_family = AF_INET;
	Addr.sin_addr.s_addr = Config.bAllowLan ? htonl(INADDR_ANY) : htonl(INADDR_LOOPBACK);
	Addr.sin_port = htons(Config.Port);
	if (bind(ListenSocket, reinterpret_cast<const sockaddr*>(&Addr), sizeof(Addr)) != 0)
	{
		const int32 Error = WSAGetLastError();
		Stop();
		return FIoStatus(EIoErrorCode::Unknown, static_cast<uint32>(Error), FString::Printf(TEXT("Failed to bind port %u"), Config.Port));
	}

	if (listen(ListenSocket, SOMAXCONN) != 0)
	{
		const int32 Error = WSAGetLastError();
		Stop();
		return FIoStatus(EIoErrorCode::Unknown, static_cast<uint32>(Error), FString::Printf(TEXT("Failed to listen on port %u"), Config.Port));
	}

	bStopRequested.store(false);
	ListenerThread = FThread(TEXT("IoStoreProxyListener"), [this] ()
	{
		ListenerThreadMain();
	});

	return FIoStatus::Ok;
}

////////////////////////////////////////////////////////////////////////////////
void FProxyServer::FImpl::Stop()
{
	bStopRequested.store(true);
	if (ListenerThread.IsJoinable())
	{
		ListenerThread.Join();
	}

	if (ListenSocket != INVALID_SOCKET)
	{
		closesocket(ListenSocket);
		ListenSocket = INVALID_SOCKET;
	}

	if (bWinsockStarted)
	{
		WSACleanup();
		bWinsockStarted = false;
	}
}

////////////////////////////////////////////////////////////////////////////////
void FProxyServer::FImpl::SetRules(TConstArrayView<FProxyTargetRule> Rules)
{
	FProxyEvent Event;
	Event.Type = EProxyEventType::RulesApplied;
	Event.TimeSeconds = Shared.GetTimeSeconds();
	Event.ChangeCount = Shared.Rules.SetRules(Rules);
	Shared.AddEvent(Event);
}

////////////////////////////////////////////////////////////////////////////////
void FProxyServer::FImpl::ListenerThreadMain()
{
	while (!bStopRequested.load(std::memory_order_relaxed))
	{
		pollfd Poll = { ListenSocket, POLLIN, 0 };
		const int32 Result = WSAPoll(&Poll, 1, Private::PollIntervalMs);
		if (Result < 0)
		{
			break;
		}

		ReapFinishedConnections();

		if (Result > 0)
		{
			AcceptConnection();
		}
	}

	CloseAllConnections();
}

////////////////////////////////////////////////////////////////////////////////
void FProxyServer::FImpl::AcceptConnection()
{
	sockaddr_in Addr = {};
	int32 AddrSize = sizeof(Addr);
	SOCKET Client = accept(ListenSocket, reinterpret_cast<sockaddr*>(&Addr), &AddrSize);
	if (Client == INVALID_SOCKET)
	{
		return;
	}

	TUniquePtr<Private::FConnection> Connection = MakeUnique<Private::FConnection>();
	Private::FConnection& ConnectionRef = *Connection;
	ConnectionRef.Shared = &Shared;
	ConnectionRef.ClientSocket = Client;
	ConnectionRef.SourceIp = Addr.sin_addr.s_addr;
	ConnectionRef.SourcePort = ntohs(Addr.sin_port);
	ConnectionRef.OpenTimeSeconds = Shared.GetTimeSeconds();
	{
		FScopeLock ScopeLock(&Lock);
		ConnectionRef.Id = ++TotalConnections;
		Connections.Add(MoveTemp(Connection));
	}

	/** Only this thread reaps connections, so the connection cannot be removed before its thread is set. */
	ConnectionRef.Thread = FThread(TEXT("IoStoreProxyConnection"), [&ConnectionRef] ()
	{
		Private::RunConnection(ConnectionRef);
	});
}

////////////////////////////////////////////////////////////////////////////////
void FProxyServer::FImpl::ReapFinishedConnections()
{
	FScopeLock ScopeLock(&Lock);
	for (int32 Index = Connections.Num() - 1; Index >= 0; --Index)
	{
		Private::FConnection& Connection = *Connections[Index];
		if (!Connection.bFinished.load(std::memory_order_acquire))
		{
			continue;
		}

		Connection.Thread.Join();
		ClosedDownloadBytes += Connection.DownloadBytes.load(std::memory_order_relaxed);
		ClosedUploadBytes += Connection.UploadBytes.load(std::memory_order_relaxed);
		Connections.RemoveAtSwap(Index);
	}
}

////////////////////////////////////////////////////////////////////////////////
void FProxyServer::FImpl::CloseAllConnections()
{
	TArray<TUniquePtr<Private::FConnection>> Closing;
	{
		FScopeLock ScopeLock(&Lock);
		for (const TUniquePtr<Private::FConnection>& Connection : Connections)
		{
			Connection->bKillRequested.store(true, std::memory_order_relaxed);
		}
		Closing = MoveTemp(Connections);
	}

	for (const TUniquePtr<Private::FConnection>& Connection : Closing)
	{
		Connection->Thread.Join();
	}

	FScopeLock ScopeLock(&Lock);
	for (const TUniquePtr<Private::FConnection>& Connection : Closing)
	{
		ClosedDownloadBytes += Connection->DownloadBytes.load(std::memory_order_relaxed);
		ClosedUploadBytes += Connection->UploadBytes.load(std::memory_order_relaxed);
	}
}

////////////////////////////////////////////////////////////////////////////////
FProxySnapshot FProxyServer::FImpl::GetSnapshot() const
{
	FProxySnapshot Snapshot;
	Snapshot.TimeSeconds = Shared.GetTimeSeconds();

	TMap<uint32, int32> OpenConnectionsByIp;
	{
		FScopeLock ScopeLock(&Lock);
		Snapshot.TotalConnections = TotalConnections;
		Snapshot.DownloadBytes = ClosedDownloadBytes;
		Snapshot.UploadBytes = ClosedUploadBytes;
		Snapshot.Connections.Reserve(Connections.Num());

		for (const TUniquePtr<Private::FConnection>& Connection : Connections)
		{
			FProxyConnectionInfo& Info = Snapshot.Connections.AddDefaulted_GetRef();
			Info.Id = Connection->Id;
			Info.SourceIp = Connection->SourceIp;
			Info.SourcePort = Connection->SourcePort;
			Info.DestinationIp = Connection->DestinationIp.load(std::memory_order_relaxed);
			Info.DestinationPort = Connection->DestinationPort.load(std::memory_order_relaxed);
			Info.State = Connection->State.load(std::memory_order_relaxed);
			Info.DownloadBytes = Connection->DownloadBytes.load(std::memory_order_relaxed);
			Info.UploadBytes = Connection->UploadBytes.load(std::memory_order_relaxed);
			Info.OpenTimeSeconds = Connection->OpenTimeSeconds;
			Info.EffectsInForce = Connection->EffectsInForce.load(std::memory_order_relaxed);
			Info.ActiveEffects = Connection->ActiveEffects.load(std::memory_order_relaxed);
			Info.StallRemainingMs = Connection->StallRemainingMs.load(std::memory_order_relaxed);

			Snapshot.DownloadBytes += Info.DownloadBytes;
			Snapshot.UploadBytes += Info.UploadBytes;

			if (Info.DestinationIp != 0)
			{
				++OpenConnectionsByIp.FindOrAdd(Info.DestinationIp);
			}
		}
	}

	FScopeLock ScopeLock(&Shared.Lock);
	Snapshot.Targets.Reserve(Shared.TargetLastSeen.Num());
	for (const TPair<uint32, double>& Seen : Shared.TargetLastSeen)
	{
		FProxyTargetInfo& Target = Snapshot.Targets.AddDefaulted_GetRef();
		Target.Ip = Seen.Key;
		Target.OpenConnections = OpenConnectionsByIp.FindRef(Seen.Key);
		Target.LastSeenSeconds = (Target.OpenConnections > 0) ? Snapshot.TimeSeconds : Seen.Value;
	}

	return Snapshot;
}

////////////////////////////////////////////////////////////////////////////////
void FProxyServer::FImpl::DrainEvents(TArray<FProxyEvent>& OutEvents)
{
	FScopeLock ScopeLock(&Shared.Lock);
	OutEvents.Append(Shared.Events);
	Shared.Events.Reset();
}

////////////////////////////////////////////////////////////////////////////////
FProxyEffectiveRule FProxyServer::FImpl::GetEffectiveRule(const FProxyTarget& Target) const
{
	return Shared.Rules.Resolve(Target);
}

////////////////////////////////////////////////////////////////////////////////
FProxyServer::FProxyServer()
	: Impl(MakeUnique<FImpl>())
{
}

////////////////////////////////////////////////////////////////////////////////
FProxyServer::~FProxyServer() = default;

////////////////////////////////////////////////////////////////////////////////
FIoStatus FProxyServer::Start(const FProxyConfig& Config)
{
	return Impl->Start(Config);
}

////////////////////////////////////////////////////////////////////////////////
void FProxyServer::Stop()
{
	Impl->Stop();
}

////////////////////////////////////////////////////////////////////////////////
void FProxyServer::SetRules(TConstArrayView<FProxyTargetRule> Rules)
{
	Impl->SetRules(Rules);
}

////////////////////////////////////////////////////////////////////////////////
FProxySnapshot FProxyServer::GetSnapshot() const
{
	return Impl->GetSnapshot();
}

////////////////////////////////////////////////////////////////////////////////
void FProxyServer::DrainEvents(TArray<FProxyEvent>& OutEvents)
{
	Impl->DrainEvents(OutEvents);
}

////////////////////////////////////////////////////////////////////////////////
FProxyEffectiveRule FProxyServer::GetEffectiveRule(const FProxyTarget& Target) const
{
	return Impl->GetEffectiveRule(Target);
}

} // namespace UE::IoStore::Proxy

#endif // PLATFORM_WINDOWS
