// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"
#include "Containers/BitArray.h"

#include "SLoPSTypes.generated.h"

namespace UE::SLoPS
{
	// Absolute tolerance for floating-point rounding in stream shapes and in test comparisons
	inline constexpr double Epsilon = 1e-6;

	// Lowest period that a config can set: 1 us, the resolution of the packet timestamps
	inline constexpr double MinPeriodFloorSeconds = 1e-6;

	// Seq is uint16, so a stream can have at most 65536 packets
	inline constexpr int32 MaxSequenceCount = 65536;
}

/**
 * SLoPS algorithm core: shared types.
 * The SLoPS/ files do no I/O. They open no sockets, read no clocks, start no threads and read no config.
 * The caller builds FSLoPSLimits from an FSLoPSConfig, once per session. The transport and session code send the streams.
 */

enum class ESLoPSTerminationReason : uint8
{
	None,
	Converged,
	GreyConverged,
	Ceiling,
	MaxFleets,
	ByteBudget,
	Timeout,
	Aborted
};



USTRUCT()
struct FSLoPSConfig
{
	GENERATED_BODY()

	// Noted as K in SLoPS formula
	UPROPERTY()
	int32  PacketsPerStream = 100;

	// Noted as N in SLoPS formula
	UPROPERTY()
	int32  StreamsPerFleet = 12;

	// Noted as f in SLoPS formula
	UPROPERTY()
	float  FleetFraction = 0.7f;

	// PCT counts increases between the floor(sqrt(K)) group medians. K is 100-500, so there are 9-21 pairs,
	// and only the count matters: > 0.7 means at least 7 of 9, or 15 of 21. Flat noise passes this about 2% of the
	// time at K = 100 and about 0.2% at K = 500. > 0.55 (5 of 9) passed about 50% of the time.
	UPROPERTY()
	float  PCTThreshold = 0.7f;

	UPROPERTY()
	float  PDTThreshold = 0.4f;

	// Noted as omega in SLoPS formula  (default 125,000 = 1 Mbit/s)
	UPROPERTY()
	uint64 ResolutionBytesPerSecond = 125000;

	// Noted as chi in SLoPS formula    (default 187,500 = 1.5 Mbit/s)
	UPROPERTY()
	uint64 GreyResolutionBytesPerSecond = 187500;

	// Noted as Lmin in SLoPS formula
	UPROPERTY()
	int32  MinPacketBytes = 200;

	// Noted as Lmax in SLoPS formula: below path MTU incl. IP/UDP headers
	UPROPERTY()
	int32  MaxPacketBytes = 1200;

	// Noted as Tmin in SLoPS formula
	UPROPERTY()
	double MinPeriodSeconds = 100e-6;

	// Noted as R0max in SLoPS formula, seeded from BWMT history or server cap
	UPROPERTY()
	uint64 InitialMaxBytesPerSecond = 0;

	// single stream > 10% loss -> abort fleet
	UPROPERTY()
	float  StreamLossAbort = 0.10f;

	// stream > 3% loss counts as moderate
	UPROPERTY()
	float  ModerateLoss = 0.03f;

	// more than this -> abort fleet
	UPROPERTY()
	int32  MaxModerateLossStreams = 3;

	// |actual gap - T| / T beyond which a gap is "bad" (T is noted as FSLoPSStreamParams::PeriodSeconds)
	UPROPERTY()
	float  SenderSpacingTolerance = 0.5f;

	// stream discarded if more gaps than this are bad
	UPROPERTY()
	float  MaxBadSpacingFraction = 0.1f;

	UPROPERTY()
	int32  MaxFleets = 16;

	UPROPERTY()
	uint64 MaxBytesBudget = 20 * 1024 * 1024;

	UPROPERTY()
	float  SessionTimeoutSeconds = 30.0f;

	// Equal to MinPeriodSeconds = the cap stays at Lmax / MinPeriodSeconds.
	// Cap = 1200 B / 8 us = 150 MB/s = 1.2 Gbit/s
	UPROPERTY()
	double FastMinPeriodSeconds = 8e-6;

	// Each stream lasts at least this long, up to MaxPacketsPerStream packets, so that a median group spans several
	// receive interrupts. At T = 100 us this gives K = 100, the standard value. Above 480 Mbit/s, K = MaxPacketsPerStream
	// sets the length: 4 ms at the cap.
	UPROPERTY()
	double MinStreamSeconds = 0.01;

	// Server limit: K <= 500
	UPROPERTY()
	int32  MaxPacketsPerStream = 500;

	// Stopping resolution above the standard ceiling, as a fraction of Rmax
	UPROPERTY()
	float  HighRateResolutionFraction = 0.02f;

	UPROPERTY()
	float  HighRateGreyResolutionFraction = 0.03f;

	// Byte budget above the standard ceiling, as seconds at the highest Rmax of the search. Up to 480 Mbit/s, one fleet
	// costs about StreamsPerFleet * MinStreamSeconds * R = 0.12 s * R, so 2 s covers MaxFleets = 16. Above 480 Mbit/s,
	// a fleet costs a fixed 7.2 MB, so MaxFleets stops the search first (at most 115 MB).
	UPROPERTY()
	float  HighRateBudgetSeconds = 2.0f;
};

// The config with every value in its valid range, and the values derived from it. Build it once per session.
// The SLoPS classes read only these values, so they do not check the config again.
struct FSLoPSLimits
{
	static FSLoPSLimits FromConfig(const FSLoPSConfig& InConfig)
	{
		FSLoPSLimits Limits;
		FSLoPSConfig& C = Limits.Config;
		C = InConfig;

		// Stream shape. Seq is uint16, so K <= 65536.
		C.PacketsPerStream = FMath::Clamp(C.PacketsPerStream, 1, UE::SLoPS::MaxSequenceCount);
		C.MaxPacketsPerStream = FMath::Clamp(C.MaxPacketsPerStream, C.PacketsPerStream, UE::SLoPS::MaxSequenceCount);
		C.MinPacketBytes = FMath::Max(C.MinPacketBytes, 1);
		C.MaxPacketBytes = FMath::Max(C.MaxPacketBytes, C.MinPacketBytes);
		C.MinPeriodSeconds = FMath::Max(C.MinPeriodSeconds, UE::SLoPS::MinPeriodFloorSeconds);
		C.FastMinPeriodSeconds = FMath::Clamp(C.FastMinPeriodSeconds, UE::SLoPS::MinPeriodFloorSeconds, C.MinPeriodSeconds);

		// Fleet and search
		C.StreamsPerFleet = FMath::Max(C.StreamsPerFleet, 1);
		C.ResolutionBytesPerSecond = FMath::Max<uint64>(C.ResolutionBytesPerSecond, 1);
		C.GreyResolutionBytesPerSecond = FMath::Max<uint64>(C.GreyResolutionBytesPerSecond, 1);
		C.MaxFleets = FMath::Max(C.MaxFleets, 1);
		C.HighRateResolutionFraction = FMath::Max(C.HighRateResolutionFraction, 0.f);
		C.HighRateGreyResolutionFraction = FMath::Max(C.HighRateGreyResolutionFraction, 0.f);
		C.HighRateBudgetSeconds = FMath::Max(C.HighRateBudgetSeconds, 0.f);

		// Derived values
		Limits.StandardMaxRate = static_cast<uint64>(FMath::FloorToDouble(C.MaxPacketBytes / C.MinPeriodSeconds));
		Limits.MaxMeasurableRate = FMath::Max<uint64>(static_cast<uint64>(FMath::FloorToDouble(C.MaxPacketBytes / C.FastMinPeriodSeconds)), 1);
		Limits.VerdictThreshold = FMath::Clamp(FMath::CeilToInt32(C.FleetFraction * static_cast<float>(C.StreamsPerFleet)), 1, C.StreamsPerFleet);
		return Limits;
	}

	const FSLoPSConfig& GetConfig() const { return Config; }

	// Highest rate with T = MinPeriodSeconds. Up to this rate, the search uses the standard rules.
	uint64 GetStandardMaxRate() const { return StandardMaxRate; }

	// Highest rate the stream shape can send
	uint64 GetMaxMeasurableRate() const { return MaxMeasurableRate; }

	// ceil(f * N), in [1, N]
	int32 GetVerdictThreshold() const { return VerdictThreshold; }

private:
	FSLoPSLimits() = default;

	FSLoPSConfig Config;
	uint64 StandardMaxRate = 1;
	uint64 MaxMeasurableRate = 1;
	int32 VerdictThreshold = 1;
};

USTRUCT()
struct FSLoPSStreamParams
{
	GENERATED_BODY()

	UPROPERTY()
	uint32 FleetId = 0;

	UPROPERTY()
	uint16 StreamIdx = 0;

	UPROPERTY()
	uint64 EffectiveRateBytesPerSecond = 0;

	UPROPERTY()
	uint64 RateBytesPerSecond = 0;		// Noted as R in SLoPS formula

	UPROPERTY()
	int32  NumPackets = 0;				// Noted as K in SLoPS formula

	UPROPERTY()
	int32  PacketBytes = 0;				// Noted as L in SLoPS formula

	UPROPERTY()
	double PeriodSeconds = 0.0;			// Noted as T in SLoPS formula

	static FSLoPSStreamParams Make(uint32 InFleetId, uint16 InStreamIdx, uint64 InRateBytesPerSecond, const FSLoPSLimits& Limits)
	{
		FSLoPSStreamParams Params;
		Params.FleetId = InFleetId;
		Params.StreamIdx = InStreamIdx;
		const FSLoPSConfig& Config = Limits.GetConfig();
		Params.NumPackets = Config.PacketsPerStream;

		// R is a divisor below
		if (!ensureMsgf(InRateBytesPerSecond > 0, TEXT("SLoPS stream requested with a rate of 0")))
		{
			InRateBytesPerSecond = 1;
		}
		Params.RateBytesPerSecond = InRateBytesPerSecond;

		const int32 Lmin = Config.MinPacketBytes;
		const int32 Lmax = Config.MaxPacketBytes;
		const double Tmin = Config.MinPeriodSeconds;
		const double TFast = Config.FastMinPeriodSeconds;
		const double Rate = static_cast<double>(InRateBytesPerSecond);
		const double IdealBytes = Rate * Tmin;

		if (IdealBytes > Lmax)
		{
			// Above Lmax / Tmin, keep L = Lmax and shorten T, down to the fast floor
			Params.PacketBytes = Lmax;
			const double Period = Lmax / Rate;
			if (Period > TFast)
			{
				Params.PeriodSeconds = Period;
				Params.EffectiveRateBytesPerSecond = InRateBytesPerSecond;
			}
			else
			{
				// R is above the cap: send the fastest shape possible and report the rate it actually sends
				Params.PeriodSeconds = TFast;
				Params.EffectiveRateBytesPerSecond = Limits.GetMaxMeasurableRate();
			}
		}
		else
		{
			// Floating-point error can put R * Tmin just above an integer. Without the Epsilon, CeilToInt32 adds a byte.
			Params.PacketBytes = FMath::Clamp(FMath::CeilToInt32(IdealBytes - UE::SLoPS::Epsilon), Lmin, Lmax);
			Params.PeriodSeconds = Params.PacketBytes / Rate;
			Params.EffectiveRateBytesPerSecond = InRateBytesPerSecond;
		}

		// Keep each stream at least MinStreamSeconds long, up to Kmax packets. Epsilon stops floating-point error from
		// adding a packet. Clamp in double: a large MinStreamSeconds from config would overflow int32.
		const int32 Kmax = Config.MaxPacketsPerStream;
		const double KForDuration = FMath::CeilToDouble(Config.MinStreamSeconds / Params.PeriodSeconds - UE::SLoPS::Epsilon);
		Params.NumPackets = static_cast<int32>(FMath::Clamp(KForDuration, static_cast<double>(Params.NumPackets), static_cast<double>(Kmax)));
		return Params;
	}

	// Noted as V in SLoPS formula
	double GetStreamDurationSeconds() const { return NumPackets * PeriodSeconds; }

	uint64 GetStreamBytes() const { return static_cast<uint64>(NumPackets) * static_cast<uint64>(PacketBytes); }
};

struct FSLoPSPacketSample
{
	explicit FSLoPSPacketSample(uint16 InSeq, int64 InSenderTimeUs, int64 InReceiveTimeUs)
		: SenderTimeUs(InSenderTimeUs), ReceiveTimeUs(InReceiveTimeUs), Seq(InSeq)
	{
	}

	int64  SenderTimeUs = 0;    // from packet header
	int64  ReceiveTimeUs = 0;   // kernel timestamp if available, else receive-thread clock
	uint16 Seq = 0;
};

struct FSLoPSStreamRecord
{
	FSLoPSStreamParams Params;
	TArray<FSLoPSPacketSample> Packets;
	int32 PacketsSentReported = -1;   // from Client_StreamSent; -1 until known
	int32 DuplicateCount = 0;
	int32 ReorderCount = 0;

	float GetLossRate() const
	{
		// The sender cannot send more than the stream requested, so clamp its report to NumPackets
		const int32 Requested = FMath::Max(Params.NumPackets, 0);
		const int32 Expected = PacketsSentReported >= 0 ? FMath::Min(PacketsSentReported, Requested) : Requested;
		if (Expected == 0)
		{
			// Nothing was sent. The trend analyzer discards the stream as TooFewPackets.
			return 0.f;
		}

		// 512 bits inline covers the server cap of 500 packets per stream without a heap allocation
		TBitArray<TInlineAllocator<16>> Seen(false, Expected);
		int32 UniqueReceived = 0;
		for (const FSLoPSPacketSample& Packet : Packets)
		{
			const uint16 SeqNum = Packet.Seq;

			if (SeqNum < Expected && !Seen[SeqNum])
			{
				Seen[SeqNum] = true;
				++UniqueReceived;
			}
		}

		return 1.f - static_cast<float>(UniqueReceived) / static_cast<float>(Expected);
	}

	void Reset(const FSLoPSStreamParams& InParams)
	{
		Params = InParams;

		// TArray::Reset keeps the allocation, and grows it to the new packet count if needed
		const int32 Capacity = FMath::Max(Params.NumPackets, 0);
		Packets.Reset(Capacity);

		PacketsSentReported = -1;
		DuplicateCount = 0;
		ReorderCount = 0;
	}
};
