// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

#if PLATFORM_WINDOWS

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "IO/IoStatus.h"
#include "Misc/EnumClassFlags.h"
#include "Templates/UniquePtr.h"

namespace UE::IoStore::Proxy
{

struct FProxyConfig
{
	/** Default port */
	uint16 Port = 24930;

	/** Listen on every interface so other devices on the LAN can connect. Otherwise listen on 127.0.0.1 only. */
	bool bAllowLan = false;
};

enum class EProxyTargetKind : uint8
{
	AllTraffic = 0,
	Ip,
};

/** What a rule applies to: every connection, or the connections to one destination IP. */
struct FProxyTarget
{
	EProxyTargetKind Kind = EProxyTargetKind::AllTraffic;

	/** IPv4 address in network byte order. Only used when Kind is Ip. */
	uint32 Ip = 0;

	static FProxyTarget AllTraffic()
	{
		return FProxyTarget();
	}

	static FProxyTarget ForIp(uint32 InIp)
	{
		return FProxyTarget{ EProxyTargetKind::Ip, InIp };
	}

	bool operator==(const FProxyTarget& Other) const = default;
};

/**
 * Effects act on the TCP byte stream, after the kernel has handled loss and reordering.
 * Download is destination to client, Upload is client to destination.
 */
enum class EProxyEffect : uint8
{
	None		= 0,
	Lag			= 1 << 0,
	Stall		= 1 << 1,
	Bandwidth	= 1 << 2,
	Corruption	= 1 << 3,
	Block		= 1 << 4,
};
ENUM_CLASS_FLAGS(EProxyEffect);

/** Every effect, in display order. */
inline constexpr EProxyEffect AllProxyEffects[] =
{
	EProxyEffect::Lag,
	EProxyEffect::Stall,
	EProxyEffect::Bandwidth,
	EProxyEffect::Corruption,
	EProxyEffect::Block
};

/** Holds all data for DelayMs before forwarding it. */
struct FLagEffect
{
	uint32 DelayMs = 300;

	bool bDownload = true;
	bool bUpload = true;

	bool operator==(const FLagEffect& Other) const = default;
};

/**
 * Holds the stream for DurationMs at random times, so it is stalled about PercentOfTime
 * of the time. Data is queued, not lost. 100% holds the stream until the rule changes.
 */
struct FStallEffect
{
	float PercentOfTime = 50.0f;
	uint32 DurationMs = 300;
	bool bDownload = true;
	bool bUpload = true;

	bool operator==(const FStallEffect& Other) const = default;
};

/** Token bucket. 0 means no cap. */
struct FBandwidthEffect
{
	uint32 KiBPerSecond = 0;
	bool bDownload = true;
	bool bUpload = true;

	bool operator==(const FBandwidthEffect& Other) const = default;
};

/**
 * Flips random bytes at random times. While data flows, each second has a PercentPerSecond chance of at least one flip,
 * per connection and direction. 100% flips a byte in every read from the socket.
 */
struct FCorruptionEffect
{
	float PercentPerSecond = 50.0f;
	bool bDownload = true;
	bool bUpload = true;

	bool operator==(const FCorruptionEffect& Other) const = default;
};

enum class EProxyBlockMode : uint8
{
	/**
	 * New connections get a SOCKS success reply but are never connected upstream, so the
	 * client times out. Open connections stop relaying. Both resume when the block ends.
	 */
	BlackHole = 0,

	/** New connections get SOCKS reply 0x02 (not allowed). Open connections are reset. */
	Refuse,
};

struct FBlockEffect
{
	EProxyBlockMode Mode = EProxyBlockMode::BlackHole;

	bool operator==(const FBlockEffect& Other) const = default;
};

enum class EProxyOverride : uint8
{
	/** Use the value from the next less specific target. */
	Inherit = 0,
	Off,
	On,
};

/** One effect on one target. Value is only used when State is On. */
template <typename EffectType>
struct TProxyOverride
{
	EProxyOverride State = EProxyOverride::Inherit;
	EffectType Value;

	bool operator==(const TProxyOverride& Other) const = default;
};

struct FProxyRule
{
	TProxyOverride<FLagEffect> Lag;
	TProxyOverride<FStallEffect> Stall;
	TProxyOverride<FBandwidthEffect> Bandwidth;
	TProxyOverride<FCorruptionEffect> Corruption;
	TProxyOverride<FBlockEffect> Block;

	bool operator==(const FProxyRule& Other) const = default;
};

struct FProxyTargetRule
{
	FProxyTarget Target;
	FProxyRule Rule;
};

/** The rule in force for a target after inheritance. */
struct FProxyEffectiveRule
{
	/** Every effect is On or Off, never Inherit. */
	FProxyRule Rule;

	/** The target each effect came from. */
	FProxyTarget LagSource;
	FProxyTarget StallSource;
	FProxyTarget BandwidthSource;
	FProxyTarget CorruptionSource;
	FProxyTarget BlockSource;
};

/** The connection itself, not the effects applied to it. */
enum class EProxyConnectionState : uint8
{
	/** SOCKS handshake or the connect to the destination in progress. */
	Connecting = 0,

	/** Both sides connected. */
	Open,

	/** One side closed. Queued bytes are being flushed before the other side is shut down. */
	Closing,
};

/** One connection relayed by the proxy. IPv4 addresses are in network byte order, ports in host byte order. */
struct FProxyConnectionInfo
{
	int32 Id = 0;
	uint32 SourceIp = 0;
	uint16 SourcePort = 0;
	uint32 DestinationIp = 0;
	uint16 DestinationPort = 0;
	EProxyConnectionState State = EProxyConnectionState::Connecting;
	uint64 DownloadBytes = 0;
	uint64 UploadBytes = 0;

	/** Seconds since the server was created. */
	double OpenTimeSeconds = 0.0;

	/** The effects in force on this connection. */
	EProxyEffect EffectsInForce = EProxyEffect::None;

	/** The effects holding data or blocking right now. */
	EProxyEffect ActiveEffects = EProxyEffect::None;

	/** Time left on the current stall, when Stall is active. */
	uint32 StallRemainingMs = 0;
};

/** A destination IP the proxy has seen. */
struct FProxyTargetInfo
{
	uint32 Ip = 0;

	/** Seconds since the server was created, of the last connect or close. Equal to the snapshot time while the IP has open connections. */
	double LastSeenSeconds = 0.0;

	int32 OpenConnections = 0;
};

struct FProxySnapshot
{
	/** Seconds since the server was created. */
	double TimeSeconds = 0.0;

	/** Number of connections accepted since the server was created, open and closed. */
	int32 TotalConnections = 0;

	/** Totals over every connection since the server was created, open and closed. */
	uint64 DownloadBytes = 0;
	uint64 UploadBytes = 0;

	/** Open connections only. */
	TArray<FProxyConnectionInfo> Connections;

	/** Every destination IP seen since the server was created. */
	TArray<FProxyTargetInfo> Targets;
};

enum class EProxyEventType : uint8
{
	/** Connected to the destination. */
	Opened = 0,

	/** Closed after Opened or BlackHoled. Byte counts are final. */
	Closed,

	/** Refused by a Block rule. */
	Refused,

	/** Accepted but held by a Block rule without connecting to the destination. */
	BlackHoled,

	/** SetRules replaced the rule set. ChangeCount is the number of effects that changed. */
	RulesApplied,
};

/** Covers connections that open and close between two snapshots. */
struct FProxyEvent
{
	EProxyEventType Type	= EProxyEventType::Opened;
	double TimeSeconds		= 0.0;
	int32 ConnectionId		= 0;
	uint32 SourceIp			= 0;
	uint32 DestinationIp	= 0;
	uint16 DestinationPort	= 0;
	uint64 DownloadBytes	= 0;
	uint64 UploadBytes		= 0;
	int32 ChangeCount		= 0;
};

/**
 * SOCKS5 proxy for testing IAS/IAX CDN traffic. Supports the CONNECT command to an IPv4
 * address without authentication. Each accepted connection runs on its own thread and
 * applies the effects of the current rules to its byte stream.
 */
class IOSTOREPROXY_API FProxyServer
{
public:
	FProxyServer();
	~FProxyServer();

	FProxyServer(const FProxyServer&) = delete;
	FProxyServer& operator=(const FProxyServer&) = delete;

	/** Returns an error instead of asserting when the listen socket cannot be set up. */
	FIoStatus Start(const FProxyConfig& Config);

	/** Closes the listen socket and every connection, and joins all threads. Returns within about 100 ms. Safe to call when not started. */
	void Stop();

	/**
	 * Replaces the whole rule set in one step. Targets not in the list inherit everything.
	 * Open connections pick up the new rules within about 100 ms. Rules are kept across Stop and Start.
	 */
	void SetRules(TConstArrayView<FProxyTargetRule> Rules);

	FProxySnapshot GetSnapshot() const;

	/** Moves the events since the last call into OutEvents. Only the most recent 4096 are kept. */
	void DrainEvents(TArray<FProxyEvent>& OutEvents);

	FProxyEffectiveRule GetEffectiveRule(const FProxyTarget& Target) const;

private:
	class FImpl;
	TUniquePtr<FImpl> Impl;
};

} // namespace UE::IoStore::Proxy

#endif // PLATFORM_WINDOWS
