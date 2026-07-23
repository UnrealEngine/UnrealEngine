// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// Includes
#include "CoreMinimal.h"
#include "Misc/Timespan.h"
#include "Net/Util/SequenceNumber.h"
#include "Net/Core/Misc/ResizableCircularQueue.h"
#include "EngineLogs.h"
#include "UObject/CoreNet.h"

struct FAckSample;
struct FSeqSample;
class FNetworkTrafficAnalyzer;
class FNetworkCongestionControl;

struct FSeqSample
{
	double Timestamp;
	int32 Seq;
	int32 PacketSize;
};

struct FAckSample
{
	double Timestamp;
	int32 Ack;
};

/**
 * A Network traffic analyzer that keeps track of useful information
 * including the RTT and uplink bandwidth of the latest received packet
 * to help the congestion control module work. It uses seq and
 * ack mechanism to track packet and use timestamp and packet size to
 * calculate RTT and bandwidth.
 */
class FNetworkTrafficAnalyzer
{
public:
	ENGINE_API FNetworkTrafficAnalyzer(FNetworkCongestionControl* InTrafficControlModule);

	ENGINE_API void OnAck(const FAckSample& AckSample);
	ENGINE_API void OnSend(const FSeqSample& SeqSample);

	double GetLatestRTT() const { return LatestRTT; }
	uint32 GetBytesInFlight() const { return BytesInFlight; }
	uint32 GetPacketsInFlight() const { return (uint32)OutPacketRecords.Count(); }

private:
	FNetworkCongestionControl* TrafficControlModule;

	/**
	 * Circular queue that keeps track of useful data of all unacked packets.
	 * Invariant:
	 * The tail of the circular queue is the first unacked packet
	 * whose packet id is OutAckedSeq + 1. The head of the circular
	 * queue is the latest sent packet whose id is equal to OutSeq.
	 */
	TResizableCircularQueue<FSeqSample> OutPacketRecords;

	using SeqT = TSequenceNumber<8, uint8>;

	double LatestUplinkBandwidth;
	double LatestRTT;
	SeqT OutSeq;					// The seq number of last sent packet.
	SeqT OutAckedSeq;				// The seq number of last acked packet.
	// Number of unacked bytes which is the sum of all packet size
	// in the OutPacketRecords.
	uint32 BytesInFlight;
	bool bInitialized;				// Whether the first packet has been sent.
};

/**
 *  One implementation of network traffic control based on the unacked bytes in flight
 *  and the estimated uplink bandwidth and propagation round-trip time. The idea is to
 *  keep the bytes in flight under the BDP(bandwidth round trip time product).
 */
class FNetworkCongestionControl
{
public:
	ENGINE_API FNetworkCongestionControl(double ConfiguredNetSpeed, uint32 MaxPackets);

	ENGINE_API void OnAck(const FAckSample& AckSample);
	ENGINE_API bool IsReadyToSend(double Timestamp) const;
	ENGINE_API void OnSend(const FSeqSample& SeqSample);

private:
	FNetworkTrafficAnalyzer Analyzer;

	double MinRTT;									// Estimated propagation round-trip time in s.
	double NetSpeed;								// Configured uplink bandwidth in bytes/sec.
	uint32 MaxPacketsAllowedInFlight;				// Max allowed packets in flight, typically the HistorySize of TSequenceHistory.

private:
	void UpdateMinRTT(double Timestamp);
	double GetMinRTT() const;
	double GetCongestionWindow() const;
};

namespace UE::Net
{
	/**
	 * Type-safe packet identifier.
	 * Internally uint64 but supports construction from int32 for interfacing with UNetConnection.
	 * Users are discouraged from trying to support wraparound of 64-bit packet identifiers, in accordance with modern internet protocols
	 * (eg. RFC 9000 § 12.3).
	 */
	class FPacketId
	{
	public:
		constexpr FPacketId() noexcept = default;
		explicit constexpr FPacketId(uint64 InPacketId) noexcept
			: Id(InPacketId)
		{}
		explicit constexpr FPacketId(int32 NetConnectionPacketId) noexcept
			: Id(static_cast<uint64>(NetConnectionPacketId))
		{}

		explicit constexpr operator uint64() const noexcept { return Id; }

		constexpr FPacketId& operator++() noexcept { ++Id; return *this; }
		constexpr FPacketId operator++(int) noexcept { FPacketId Original(*this); ++Id; return Original; }
		constexpr FPacketId& operator--() noexcept { --Id; return *this; }
		constexpr FPacketId operator--(int) noexcept { FPacketId Original(*this); --Id; return Original; }
		constexpr FPacketId operator+(uint64 Diff) const noexcept { return FPacketId(Id + Diff); }
		constexpr FPacketId operator-(uint64 Diff) const noexcept { return FPacketId(Id - Diff); }
		constexpr FPacketId& operator+=(uint64 Diff) noexcept { Id += Diff; return *this; }
		constexpr FPacketId& operator-=(uint64 Diff) noexcept { Id -= Diff; return *this; }

		friend constexpr bool operator==(FPacketId Left, FPacketId Right) noexcept { return Left.Id == Right.Id; }
		friend constexpr bool operator!=(FPacketId Left, FPacketId Right) noexcept { return Left.Id != Right.Id; }
		friend constexpr bool operator<(FPacketId Left, FPacketId Right) noexcept { return Left.Id < Right.Id; }
		friend constexpr bool operator>(FPacketId Left, FPacketId Right) noexcept { return Left.Id > Right.Id; }
		friend constexpr bool operator<=(FPacketId Left, FPacketId Right) noexcept { return Left.Id <= Right.Id; }
		friend constexpr bool operator>=(FPacketId Left, FPacketId Right) noexcept { return Left.Id >= Right.Id; }

		friend void Swap(FPacketId& Left, FPacketId& Right) noexcept { Swap(Left.Id, Right.Id); }

		friend constexpr uint32 GetTypeHash(const FPacketId& PacketId) noexcept
		{
			return static_cast<uint32>(PacketId.Id >> 32) ^ static_cast<uint32>(PacketId.Id);
		}

	private:
		uint64 Id = 0;
	};

	/**
	 * Congestion controller based on QUIC Congestion Control, RFC 9002 Section 7.
	 * Compared to FNetworkCongestionControl, this controller adapts to packet loss as a congestion indicator and reduces the send window under
	 * congestion, making it much fairer and reducing load on receivers.
	 */
	class FCongestionController
	{
	public:
		// RFC 9002 § 7.3.
		enum class EState : uint8
		{
			SlowStart,
			RecoveryPeriod,
			CongestionAvoidance,
		};

		// How many bytes remain available in the congestion window.
		uint32 BytesAvailable() const;
		void OnSend(const FPacketId PacketId, const uint32 NumBytes);
		void OnAck(const FPacketId PacketId);
		void OnNak(const FPacketId PacketId);

		// Called when an Explicit Congestion Notification is received, for example a CE indication from the IP (v4 or v6) header.
		void OnCongestionNotification();

	private:
		static const FTimespan AntiStallInterval;

		EState GetState() const;
		bool IsInSlowStart() const;
		bool IsInRecoveryPeriod() const;
		bool IsInCongestionAvoidance() const;

		void StartRecoveryPeriod();
		void EndRecoveryPeriod();

		// Execute NAK handling for all unacknowledged packets up to but not including the specified packet.
		void ProcessImpliedNAKs(const FPacketId NextPacket);

		// Process a NAK, indicating whether it was a real NAK from the network or an implicit NAK produced by a subsequent ACK/NAK.
		void OnNakInternal(const FPacketId PacketId, const bool bImplicit);

		// Map of packet id to number of bytes.
		TMap<FPacketId, uint32> PacketSizes;

		uint32 BytesInFlight = 0;
		uint32 CongestionWindow = 10 * MAX_PACKET_SIZE; // RFC 9002 § 7.2.
		uint32 SlowStartThreshold = UINT32_MAX; // Starts infinite

		// Number of bytes acked (up to the congestion window).
		uint32 AckedBytesBalance = 0;

		// Probe timeout in FPlatformTime::Seconds() units.
		double ProbeTimeout = std::numeric_limits<double>::max();

		// Last packet for which an ACK or NAK was received.
		// For generating implicit NAKs for unacknowledged packets.
		// Once the first receipt is received this always has a value.
		TOptional<FPacketId> LastPacketReceipt;

		// First packet sent during recovery period; when ACK/NAKed (one round-trip) the recovery period ends.
		TOptional<FPacketId> FirstPacketIdDuringRecoveryPeriod;

		bool bInRecoveryPeriod = false;
	};

} // namespace UE::Net
