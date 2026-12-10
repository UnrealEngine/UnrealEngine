// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "HAL/Platform.h"
#include "IPAddress.h"
#include "Templates/SharedPointer.h"

/**
 * The game server's side of address probing: a client about to connect sends the QoS UDP ping datagram to each of the server's addresses and
 * the server sends it back as the reply FUDPPing::MakeEchoReply describes, carrying the delay between arrival and reply so a loading server's
 * frame is not read as path latency. Nothing authenticates the sender, so replies are rate limited per source and in total.
 */
namespace UE::Net::EchoResponder
{
	inline constexpr int32 ProbeSizeBytes = 22;

	// Whether Data is one probe datagram (FUDPPing::IsEchoRequest).
	[[nodiscard]] ENGINE_API bool IsProbe(const uint8* Data, int32 NumBytes);

	// A source a reply may go to: not multicast, broadcast or unspecified, which would make the reply a reflection.
	[[nodiscard]] ENGINE_API bool IsUnicastSource(const FInternetAddr& Source);

	// Builds the reply to a probe: the probe marked as a reply, which IsProbe rejects, carrying the server's delay. False unless Probe is one.
	[[nodiscard]] ENGINE_API bool MakeReply(const uint8* Probe, int32 NumBytes, double ServerDelaySeconds, uint8 (&OutReply)[ProbeSizeBytes]);

	/**
	 * Counters on every net driver's UNetworkMetricsDatabase, counted by server UIpNetDrivers: probes this server answered, and probes it dropped by
	 * reason: a source's rate, the frame budget, an escalated DDoS state, or anything else, such as an unusable source or a server not accepting
	 * connections. A responder that is off counts in none.
	 */
	extern ENGINE_API const FName RepliesMetric;
	extern ENGINE_API const FName DroppedRateMetric;
	extern ENGINE_API const FName DroppedFrameMetric;
	extern ENGINE_API const FName DroppedDDoSMetric;
	extern ENGINE_API const FName DroppedOtherMetric;

	/**
	 * A token bucket per source over the replies, behind the driver's per-frame reply budget. A source is an address without its port, or an
	 * IPv6 /64. Past MaxSources the stalest bucket goes, so forged sources cannot shut probing off for everyone.
	 */
	class FReplyRateLimit
	{
	public:
		ENGINE_API explicit FReplyRateLimit(int32 InMaxSources = 1024);

		// Whether a reply to Source may go out now, taking the token when it may: a new source starts with Burst tokens, refilled at
		// RepliesPerSecond; at MaxSources sources it displaces the stalest, and starts with a second's worth, clamped to [1, Burst], if that one was
		// still refilling.
		[[nodiscard]] ENGINE_API bool Allow(const FInternetAddr& Source, double RepliesPerSecond, double Burst, double Now);

		[[nodiscard]] int32 Num() const { return Buckets.Num(); }

		struct FBucket
		{
			double Tokens = 0.0;
			double LastRefill = 0.0;
		};

		/** A source as the limit sees it: an IPv4 address as its mapped IPv6 form, an IPv6 address as its /64; keyed and hashed as 16 bytes. */
		struct FSourceKey
		{
			FSourceKey() = default;
			/** Keys Source: an IPv4 address as its mapped form, an IPv6 address as its /64, an address of another kind as all zeros. */
			ENGINE_API explicit FSourceKey(const FInternetAddr& Source);

			uint8 Bytes[16] = {};

			friend bool operator==(const FSourceKey& A, const FSourceKey& B) { return FMemory::Memcmp(A.Bytes, B.Bytes, sizeof(A.Bytes)) == 0; }
			ENGINE_API friend uint32 GetTypeHash(const FSourceKey& Key);
		};

	private:

		TMap<FSourceKey, FBucket> Buckets;
		int32 MaxSources;
	};
}
