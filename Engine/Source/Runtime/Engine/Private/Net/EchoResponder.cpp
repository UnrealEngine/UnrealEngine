// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Net/EchoResponder.h"
#include "Hash/SipHash.h"
#include "Icmp.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"

namespace UE::Net::EchoResponder
{
	const FName RepliesMetric("EchoResponder.Replies");
	const FName DroppedRateMetric("EchoResponder.DroppedRate");
	const FName DroppedFrameMetric("EchoResponder.DroppedFrame");
	const FName DroppedDDoSMetric("EchoResponder.DroppedDDoS");
	const FName DroppedOtherMetric("EchoResponder.DroppedOther");

	bool IsProbe(const uint8* Data, const int32 NumBytes)
	{
		static_assert(ProbeSizeBytes == FUDPPing::EchoPacketSize);
		return FUDPPing::IsEchoRequest(Data, NumBytes);
	}

	bool IsUnicastSource(const FInternetAddr& Source)
	{
		// An implementation without bytes to view describes them through GetRawIp.
		TArray<uint8> Copied;
		TConstArrayView<uint8> Raw = Source.ViewRawAddress();
		if (Raw.IsEmpty())
		{
			Copied = Source.GetRawIp();
			Raw = Copied;
		}
		if (Raw.Num() == 16)
		{
			if (!FInternetAddr::IsIPv4Mapped(Raw))
			{
				const bool bUnspecified = !Raw.ContainsByPredicate([](const uint8 Byte) { return Byte != 0; });
				const bool bMulticast = Raw[0] == 0xff; // ff00::/8
				return !bUnspecified && !bMulticast;
			}
			// An IPv4-mapped address is judged as its IPv4 address.
			Raw = Raw.RightChop(12);
		}
		if (Raw.Num() != 4)
		{
			return false;
		}
		const bool bUnspecified = (Raw[0] | Raw[1] | Raw[2] | Raw[3]) == 0;
		const bool bBroadcast = (Raw[0] & Raw[1] & Raw[2] & Raw[3]) == 255;
		const bool bMulticastOrReserved = Raw[0] >= 224; // 224.0.0.0/4 and 240.0.0.0/4
		return !bUnspecified && !bBroadcast && !bMulticastOrReserved;
	}

	bool MakeReply(const uint8* Probe, const int32 NumBytes, const double ServerDelaySeconds, uint8 (&OutReply)[ProbeSizeBytes])
	{
		if (!IsProbe(Probe, NumBytes))
		{
			return false;
		}
		constexpr double MaxServerDelaySeconds = 4000.0; // uint32 microseconds hold 4294 s
		const uint32 ServerDelayMicroseconds = static_cast<uint32>(FMath::Clamp(ServerDelaySeconds, 0.0, MaxServerDelaySeconds) * 1000000.0);
		return FUDPPing::MakeEchoReply(Probe, NumBytes, ServerDelayMicroseconds, OutReply);
	}

	FReplyRateLimit::FReplyRateLimit(const int32 InMaxSources)
		: MaxSources(FMath::Max(InMaxSources, 1))
	{
	}

	uint32 GetTypeHash(const FReplyRateLimit::FSourceKey& Key)
	{
		// A random key keeps chosen sources from colliding on purpose.
		static const UE::FSipHashKey HashKey = UE::FSipHashKey::MakeRandom();
		const uint64 Hash = UE::SipHash13(HashKey, Key.Bytes, sizeof(Key.Bytes));
		return static_cast<uint32>(Hash) ^ static_cast<uint32>(Hash >> 32);
	}

	FReplyRateLimit::FSourceKey::FSourceKey(const FInternetAddr& Source)
	{
		// An IPv4 source keys as its mapped form, so a host counts once however the socket saw it; an IPv6 source rounds up to the /64, the
		// smallest end-site assignment (RFC 6177). An implementation without bytes to view describes them through GetRawIp.
		TArray<uint8> Copied;
		TConstArrayView<uint8> Raw = Source.ViewRawAddress();
		if (Raw.IsEmpty())
		{
			Copied = Source.GetRawIp();
			Raw = Copied;
		}
		if (Raw.Num() == 4)
		{
			Bytes[10] = 0xff;
			Bytes[11] = 0xff;
			FMemory::Memcpy(Bytes + 12, Raw.GetData(), 4);
		}
		else if (Raw.Num() == 16)
		{
			FMemory::Memcpy(Bytes, Raw.GetData(), FInternetAddr::IsIPv4Mapped(Raw) ? 16 : 8);
		}
	}

	// Refills to Capacity at Rate since the last refill, then takes one token if there is one.
	static bool TakeToken(FReplyRateLimit::FBucket& Bucket, const double Capacity, const double Rate, const double Now)
	{
		Bucket.Tokens = FMath::Min(Capacity, Bucket.Tokens + (Now - Bucket.LastRefill) * Rate);
		Bucket.LastRefill = Now;
		if (Bucket.Tokens < 1.0)
		{
			return false;
		}
		Bucket.Tokens -= 1.0;
		return true;
	}

	bool FReplyRateLimit::Allow(const FInternetAddr& Source, const double RepliesPerSecond, const double Burst, const double Now)
	{
		// Also refuses a NaN rate.
		if (!(RepliesPerSecond > 0.0))
		{
			return false;
		}
		const FSourceKey Key(Source);
		const double Capacity = FMath::Max(Burst, 1.0);
		FBucket* Bucket = Buckets.Find(Key);
		if (Bucket == nullptr)
		{
			// A quiet source gets one burst and then the rate. Past MaxSources the stalest bucket makes room; a newcomer that displaces a bucket
			// still refilling starts with a second's worth, clamped to [1, Capacity], so sources rotating through a full table cannot each draw a
			// burst.
			double Tokens = Capacity;
			if (Buckets.Num() >= MaxSources)
			{
				FSourceKey Stalest;
				double Oldest = TNumericLimits<double>::Max();
				for (const TPair<FSourceKey, FBucket>& Pair : Buckets)
				{
					if (Pair.Value.LastRefill < Oldest)
					{
						Oldest = Pair.Value.LastRefill;
						Stalest = Pair.Key;
					}
				}
				Buckets.Remove(Stalest);
				if (Now - Oldest < Capacity / RepliesPerSecond)
				{
					Tokens = FMath::Clamp(RepliesPerSecond, 1.0, Capacity);
				}
			}
			Bucket = &Buckets.Add(Key, FBucket{ Tokens, Now });
		}
		return TakeToken(*Bucket, Capacity, RepliesPerSecond, Now);
	}
}
