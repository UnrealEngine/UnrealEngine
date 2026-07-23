// Copyright Epic Games, Inc. All Rights Reserved.

// Includes
#include "Net/TrafficControl.h"
#include "CoreGlobals.h"
#include "EngineLogs.h"

#include <inttypes.h>
#include <limits>

#if UE_BUILD_SHIPPING
# define LOG_NET_CONGESTION_CONTROL_MAX_LOG_LEVEL Verbose
#else
# define LOG_NET_CONGESTION_CONTROL_MAX_LOG_LEVEL VeryVerbose
#endif

DEFINE_LOG_CATEGORY_STATIC(LogNetCongestionControl, Log, LOG_NET_CONGESTION_CONTROL_MAX_LOG_LEVEL);
#undef LOG_NET_CONGESTION_CONTROL_MAX_LOG_LEVEL

FNetworkCongestionControl::FNetworkCongestionControl(double ConfiguredNetSpeed, uint32 MaxPackets) :
	Analyzer(this),
	MinRTT(10),
	NetSpeed(ConfiguredNetSpeed),
	MaxPacketsAllowedInFlight(MaxPackets)
{}

void FNetworkCongestionControl::UpdateMinRTT(double Timestamp)
{
	double LatestRTT = Analyzer.GetLatestRTT();
	if (LatestRTT <= MinRTT)
	{
		MinRTT = LatestRTT;
	}
	else
	{
		MinRTT = 0.9 * MinRTT + 0.1 * LatestRTT;
	}
}

double FNetworkCongestionControl::GetMinRTT() const
{
	return MinRTT;
}

void FNetworkCongestionControl::OnAck(const FAckSample& AckSample)
{
	Analyzer.OnAck(AckSample);
	UpdateMinRTT(AckSample.Timestamp);
}

bool FNetworkCongestionControl::IsReadyToSend(double Timestamp) const
{
	uint32 BytesInFlight = Analyzer.GetBytesInFlight();
	uint32 PacketsInFlight = Analyzer.GetPacketsInFlight();
	double CongestionWindow = GetCongestionWindow();
	if (BytesInFlight >= CongestionWindow || PacketsInFlight >= MaxPacketsAllowedInFlight)
	{
		UE_LOG(LogNetTraffic, Verbose,
			TEXT("%" UINT64_FMT ": Not ready to send, BytesInFlight: %d, PacketsInFlight: %d, CongestionWindow: %f, MinRTT: %f"),
			GFrameCounter, BytesInFlight, PacketsInFlight, CongestionWindow, GetMinRTT());
		return false;
	}

	UE_LOGF(LogNetTraffic, VeryVerbose,
		"BytesInFlight: %d, PacketsInFlight: %d, CongestionWindow: %f, MinRTT: %f",
		BytesInFlight, PacketsInFlight, CongestionWindow, GetMinRTT());
	return true;
}

void FNetworkCongestionControl::OnSend(const FSeqSample& SeqSample)
{
	Analyzer.OnSend(SeqSample);
}

double FNetworkCongestionControl::GetCongestionWindow() const
{
	return GetMinRTT() * NetSpeed;
}

FNetworkTrafficAnalyzer::FNetworkTrafficAnalyzer(FNetworkCongestionControl* InTrafficControlModule) :
	TrafficControlModule(InTrafficControlModule),
	OutPacketRecords(8),
	LatestUplinkBandwidth(0),
	LatestRTT(0),
	OutSeq(0),
	OutAckedSeq(0),
	BytesInFlight(0),
	bInitialized(false)
{}

void FNetworkTrafficAnalyzer::OnSend(const FSeqSample& SeqSample)
{
	SeqT Seq(SeqSample.Seq);

	if (!bInitialized || (Seq == OutSeq + SeqT(1)))
	{
		OutSeq = SeqT(Seq);

		// First packet sent
		if (!bInitialized)
		{
			OutAckedSeq = OutSeq - SeqT(1);
		}

		bInitialized = true;
		check(OutSeq != OutAckedSeq);
	}
	else
	{
		UE_LOGF(LogNet, Error, "Sending out of order packet, expected: %d, actual: %d", (OutSeq + SeqT(1)).Get(), Seq.Get());
		return;
	}

	BytesInFlight += SeqSample.PacketSize;
	OutPacketRecords.Enqueue(SeqSample);

	UE_LOGF(LogNet, VeryVerbose, "FNetworkTrafficAnalyzer::OnSend, BytesInFlight: %d, "
		"PacketsInFlight: %d, OutSeq: %d, OutAckedSeq: %d",
		BytesInFlight, GetPacketsInFlight(), OutSeq.Get(), OutAckedSeq.Get());
}

void FNetworkTrafficAnalyzer::OnAck(const FAckSample& AckSample)
{
	SeqT Ack(AckSample.Ack);

	int32 AckNum = SeqT::Diff(Ack, OutAckedSeq);
	if (AckNum <= 0)
	{
		return;
	}

	UE_LOGF(LogNet, VeryVerbose, "FNetworkTrafficAnalyzer::OnAck, Ack: %d, AckNum: %d",
		Ack.Get(), AckNum);

	check((OutAckedSeq + SeqT(1)) == SeqT(OutPacketRecords.Peek().Seq));

	// Process history acks
	for (int i = 1; i < AckNum; ++i)
	{
		const FSeqSample& PacketRecord = OutPacketRecords.Peek();
		BytesInFlight -= PacketRecord.PacketSize;
		OutPacketRecords.Pop();
	}

	// Process current ack
	const FSeqSample& PacketRecord = OutPacketRecords.Peek();
	check(Ack == SeqT(PacketRecord.Seq));
	BytesInFlight -= PacketRecord.PacketSize;
	LatestRTT = AckSample.Timestamp - PacketRecord.Timestamp;
	if (LatestRTT > 0)
	{
		LatestUplinkBandwidth = PacketRecord.PacketSize / LatestRTT;
	}
	OutPacketRecords.Pop();

	OutAckedSeq = Ack;

	UE_LOGF(LogNet, VeryVerbose, "FNetworkTrafficAnalyzer::OnAck, BytesInFlight: %d, "
		"PacketsInFlight: %d, LatestRTT: %f, LatestUplinkBandwidth: %f, OutSeq: %d, OutAckedSeq: %d",
		BytesInFlight, GetPacketsInFlight(), LatestRTT, LatestUplinkBandwidth, OutSeq.Get(), OutAckedSeq.Get());
}

namespace UE::Net
{
	// The RFC 9000 equivalent PTO timer behavior is roughly RTT x (4 x variance) x 2. With an initial RTT recommendation of 333 ms a value of
	// approximately 1 second is similar. TCP uses 1 second as its initial RTO (RFC 6298 Section 2, rule 2.4).
	/* static */ const FTimespan FCongestionController::AntiStallInterval = FTimespan::FromMilliseconds(500);

	uint32 FCongestionController::BytesAvailable() const
	{
		uint64 Available = BytesInFlight < CongestionWindow ? CongestionWindow - BytesInFlight : 0;

		// Variance from RFC 9002: rather than ping packets and PTO-based stall prevention, increase the congestion window periodically to prevent
		// stalling.
		// Once the stall resolves a number of acknowledgements (typically NAKs) will be generated for the lost packets, freeing up BytesInFlight.
		const double Now = FPlatformTime::Seconds();
		if (Now > ProbeTimeout)
		{
			const FTimespan TimeSincePTO = FTimespan::FromSeconds(Now) - FTimespan::FromSeconds(ProbeTimeout);
			// Determine how many times the interval has passed.
			const double Ratio = FTimespan::Ratio(TimeSincePTO, AntiStallInterval);
			if (Ratio > 0.0)
			{
				Available += static_cast<uint64>(FMath::Floor(Ratio)) * MAX_PACKET_SIZE;
			}
		}

		const uint32 BytesAvailableU32 = static_cast<uint32>(FMath::Clamp<uint64>(Available, 0, std::numeric_limits<uint32>::max()));
		UE_LOGF(LogNetCongestionControl, VeryVerbose, "Congestion window bytes available: %" PRIu32, BytesAvailableU32);
		return BytesAvailableU32;
	}

	void FCongestionController::OnSend(const FPacketId PacketId, const uint32 NumBytes)
	{
		if (!ensure(std::numeric_limits<uint32>::max() - BytesInFlight >= NumBytes))
		{
			return;
		}

		const int32 MapSize = PacketSizes.Num();
		PacketSizes.Emplace(PacketId, NumBytes);
		ensure(PacketSizes.Num() == MapSize + 1);
		BytesInFlight += NumBytes;

		if (BytesInFlight > CongestionWindow) [[unlikely]]
		{
			UE_LOGF(
				LogNetCongestionControl,
				Verbose,
				"Sent packet exceeds congestion window. Window:%7" PRIu32 ", In flight:%7" PRIu32,
				CongestionWindow,
				BytesInFlight);
		}

		if (IsInRecoveryPeriod())
		{
			if (!FirstPacketIdDuringRecoveryPeriod.IsSet())
			{
				FirstPacketIdDuringRecoveryPeriod = PacketId;
			}
		}

		ProbeTimeout = FPlatformTime::Seconds() + AntiStallInterval.GetTotalSeconds();
	}

	void FCongestionController::OnAck(const FPacketId PacketId)
	{
		UE_LOGF(LogNetCongestionControl, VeryVerbose, "ACK Packet %" PRIu64, uint64(PacketId));

		uint32 NumBytes = 0;
		const bool bFound = PacketSizes.RemoveAndCopyValue(PacketId, NumBytes);
		if (!bFound)
		{
			// Duplicate ACK, ignore.
			return;
		}

		ProcessImpliedNAKs(PacketId);
		if (!LastPacketReceipt.IsSet() || LastPacketReceipt.GetValue() < PacketId)
		{
			LastPacketReceipt = PacketId;
		}

		if (!ensure(NumBytes <= BytesInFlight))
		{
			BytesInFlight = 0;
			return;
		}
		BytesInFlight -= NumBytes;

		switch (GetState())
		{
		case EState::SlowStart: // RFC 9002 § 7.3.1
			// Saturating add
			if (LIKELY(std::numeric_limits<decltype(CongestionWindow)>::max() - CongestionWindow > NumBytes))
			{
				CongestionWindow += NumBytes;
			}
			else
			{
				CongestionWindow = std::numeric_limits<decltype(CongestionWindow)>::max();
			}

			break;

		case EState::RecoveryPeriod: // RFC 9002 § 7.3.2
			if (FirstPacketIdDuringRecoveryPeriod.IsSet() && PacketId >= FirstPacketIdDuringRecoveryPeriod.GetValue())
			{
				EndRecoveryPeriod();
			}

			break;

		case EState::CongestionAvoidance: // RFC 9002 § 7.3.3
			AckedBytesBalance += NumBytes;
			if (AckedBytesBalance >= CongestionWindow)
			{
				AckedBytesBalance %= CongestionWindow;
				CongestionWindow += MAX_PACKET_SIZE;
			}
			break;
		}
	}

	void FCongestionController::OnNak(const FPacketId PacketId)
	{
		constexpr bool bImplicit = false;
		OnNakInternal(PacketId, bImplicit);
	}

	void FCongestionController::OnNakInternal(const FPacketId PacketId, const bool bImplicit)
	{
		UE_LOGF(LogNetCongestionControl, VeryVerbose, "NAK Packet %" PRIu64, uint64(PacketId));

		uint32 NumBytes = 0;
		const bool bFound = PacketSizes.RemoveAndCopyValue(PacketId, NumBytes);
		if (!bFound)
		{
			// Duplicate NAK, ignore.
			return;
		}

		if (!ensure(NumBytes <= BytesInFlight))
		{
			BytesInFlight = 0;
			return;
		}
		BytesInFlight -= NumBytes;

		if (!IsInRecoveryPeriod())
		{
			StartRecoveryPeriod();
		}

		if (bImplicit)
		{
			// No more extra handling; the top level ("real") ACK/NAK handling will update the LastPacketReceipt and invoke this function for each
			// subsequent implied packet receipt up to the current real packet receipt.
			return;
		}

		// Produce implied NAKs for any preceding packets.
		ProcessImpliedNAKs(PacketId);

		if (!LastPacketReceipt.IsSet() || LastPacketReceipt.GetValue() < PacketId)
		{
			LastPacketReceipt = PacketId;
		}
	}

	void FCongestionController::OnCongestionNotification()
	{
		if (IsInRecoveryPeriod())
		{
			return;
		}

		StartRecoveryPeriod();
	}

	FCongestionController::EState FCongestionController::GetState() const
	{
		return
			  bInRecoveryPeriod
			? EState::RecoveryPeriod
			: CongestionWindow < SlowStartThreshold
			? EState::SlowStart
			: EState::CongestionAvoidance;
	}

	bool FCongestionController::IsInSlowStart() const
	{
		return CongestionWindow < SlowStartThreshold;
	}

	bool FCongestionController::IsInRecoveryPeriod() const
	{
		return bInRecoveryPeriod;
	}

	bool FCongestionController::IsInCongestionAvoidance() const
	{
		return CongestionWindow >= SlowStartThreshold && !bInRecoveryPeriod;
	}

	void FCongestionController::StartRecoveryPeriod()
	{
		static constexpr uint32 MinWindowSize = 2 * MAX_PACKET_SIZE; // RFC 9002 § 7.2.

		if (!ensure(!IsInRecoveryPeriod()))
		{
			return;
		}

		bInRecoveryPeriod = true;
		FirstPacketIdDuringRecoveryPeriod.Reset(); // Should already be the case
		SlowStartThreshold = CongestionWindow / 2;
		// CongestionWindow must be reduced before exiting the recovery period. It MAY be reduced gradually, but simplest to reduce it immediately.
		CongestionWindow = FMath::Max(CongestionWindow / 2, MinWindowSize);
		UE_LOGF(
			LogNetCongestionControl,
			Verbose,
			"Recovery period start; SlowStartThreshold=%" PRIu32 ", CongestionWindow=%" PRIu32,
			SlowStartThreshold,
			CongestionWindow);
	}

	void FCongestionController::EndRecoveryPeriod()
	{
		UE_LOGF(LogNetCongestionControl, Verbose, "Recovery period end");
		bInRecoveryPeriod = false;
		FirstPacketIdDuringRecoveryPeriod.Reset();
	}

	void FCongestionController::ProcessImpliedNAKs(const FPacketId NextPacket)
	{
		if (UNLIKELY(!LastPacketReceipt.IsSet()))
		{
			return;
		}

		// Max packet range to produce NAKs for.
		static constexpr uint64 MAX_DISTANCE = 100'000;
		if (UNLIKELY(LastPacketReceipt.GetValue() + MAX_DISTANCE < NextPacket))
		{
			// Don't log at a default log level to avoid DoS via logspam on forged receipts.
			UE_LOGF(LogNetCongestionControl, Verbose, "Excessive ACK/NAK range, skipping implicit NAKs");
			return;
		}

		for (FPacketId Id = LastPacketReceipt.GetValue(); ++Id < NextPacket; )
		{
			UE_LOGF(LogNetCongestionControl, VeryVerbose, "Implied NAK Packet %" PRIu64, uint64(Id));
			constexpr bool bImplicit = true;
			OnNakInternal(Id, bImplicit);
		}
	}

} // namespace UE::Net
