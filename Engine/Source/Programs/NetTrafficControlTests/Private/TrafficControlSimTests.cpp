// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMisc.h"
#include "Math/RandomStream.h"
#include "Net/TrafficControl.h"
#include "TrafficControlTestUtil.h"

#include <catch2/catch_test_macros.hpp>
#include <cstdio>
#include <deque>

/**
 * The controller driven through a simulated path, for the one condition a loopback test cannot produce: a sender that saturates the bottleneck.
 * A tick-driven sender feeds a drop-tail or CoDel queue that drains at a fixed rate into a propagation delay; a frame-driven receiver acknowledges
 * and reports gaps as FNetPacketNotify does. Deterministic, so a change in the numbers is a change in the controller.
 *
 * A report more than a specification: the assertions are sanity bounds, and the table is the result.
 */
namespace
{
	using UE::Net::FCongestionController;
	using UE::Net::FPacketId;
	using Util = UE::Net::FCongestionControllerTestUtil;

	constexpr uint32 PacketBytes = Util::SegmentSize;
	constexpr double TickSeconds = 1.0 / 30.0;
	constexpr double ReceiverFrameSeconds = 1.0 / 60.0; // a client at 60 Hz
	constexpr double StepSeconds = 0.001;
	constexpr double StartTime = 1000.0;

	struct FPipe
	{
		const char* Name;
		double RateBytesPerSecond;
		double OneWayDelaySeconds;
		uint32 BufferBytes; // 0 is unbounded
		bool bCoDel;
		double RandomLoss;
	};

	struct FSender
	{
		const char* Name;
		bool bController;
		float CruiseGain;          // net.CongestionControl.CruiseGain; 0 leaves the CUBIC window as the only limit
		int32 MaxPacketsPerTick;
		bool bPaced = false;       // spread the tick's packets across the tick instead of sending them together
		bool bOracle = false;      // knows the path: paces at the link rate with in flight held at the BDP; the bound the variants are measured against
		int32 MaxInFlightPackets = 0; // a sequence window, as UE's FNetPacketNotify has; 0 is none
		float ProbeGain = 1.25f;   // net.CongestionControl.ProbeGain
	};

	struct FPacket
	{
		uint64 Id;
		double EnqueuedAt;
	};

	struct FAck
	{
		double ArrivesAt;
		uint64 Id;
		TArray<uint64> Naks;
	};

	struct FResult
	{
		double ThroughputBytesPerSecond = 0.0;
		double QueueMeanMs = 0.0, QueueP50Ms = 0.0, QueueP90Ms = 0.0, QueueP99Ms = 0.0;
		uint32 Drops = 0;
		double InFlightMeanBytes = 0.0;
		TMap<char, int32> LimiterTicks;
		// The controller's own view at the end of the run.
		double MinRTTMs = 0.0, SRTTMs = 0.0, RateBytesPerSecond = 0.0, CapMeanBytes = 0.0, CruiseInFlightMeanBytes = 0.0;
		int32 ProbeTicks = 0;
	};

	struct FCoDel // RFC 8289 § 5.5's reference dequeue logic
	{
		static constexpr double Target = 0.005;
		static constexpr double Interval = 0.100;
		double FirstAboveTime = 0.0;
		double DropNext = 0.0;
		int32 Count = 0;
		int32 LastCount = 0;
		bool bDropping = false;

		bool ShouldDrop(const double Now, const double Sojourn, const uint32 QueueBytes)
		{
			bool bOkToDrop = false;
			if (Sojourn < Target || QueueBytes <= PacketBytes)
			{
				FirstAboveTime = 0.0;
			}
			else if (FirstAboveTime == 0.0)
			{
				FirstAboveTime = Now + Interval;
			}
			else if (Now >= FirstAboveTime)
			{
				bOkToDrop = true;
			}

			if (bDropping)
			{
				if (!bOkToDrop)
				{
					bDropping = false;
					return false;
				}
				if (Now >= DropNext)
				{
					++Count;
					DropNext += Interval / FMath::Sqrt(static_cast<double>(Count));
					return true;
				}
				return false;
			}

			if (bOkToDrop)
			{
				bDropping = true;
				// Re-entering soon after leaving resumes near the previous drop rate.
				const int32 Delta = Count - LastCount;
				Count = (Delta > 1 && Now - DropNext < 16 * Interval) ? Delta : 1;
				DropNext = Now + Interval / FMath::Sqrt(static_cast<double>(Count));
				LastCount = Count;
				return true;
			}
			return false;
		}
	};

	struct FScopedCVar
	{
		IConsoleVariable* Var;
		float Previous = 0.0f;
		explicit FScopedCVar(const TCHAR* Name, const float Value)
			: Var(IConsoleManager::Get().FindConsoleVariable(Name))
		{
			INFO("CVar " << TCHAR_TO_UTF8(Name));
			REQUIRE(Var != nullptr); // or the table would compare variants that were never configured
			Previous = Var->GetFloat();
			Var->Set(Value, ECVF_SetByCode);
			REQUIRE(FMath::IsNearlyEqual(Var->GetFloat(), Value)); // set at a higher priority, it would not take
		}
		~FScopedCVar()
		{
			if (Var)
			{
				Var->Set(Previous, ECVF_SetByCode); // The value is restored; the priority cannot be, since a lower one is refused.
			}
		}
	};


	static char LimiterChar(const FCongestionController::ELimiter Limiter)
	{
		switch (Limiter)
		{
		case FCongestionController::ELimiter::CUBICWindow: return 'W';
		case FCongestionController::ELimiter::BDPCap: return 'B';
		case FCongestionController::ELimiter::PTOProbe: return 'P';
		case FCongestionController::ELimiter::ProportionalRateReduction: return 'R';
		default: return 'L';
		}
	}

	static FResult Simulate(const FPipe& Pipe, const FSender& Sender, const double DurationSeconds, const double WarmupSeconds, const bool bTrace = false)
	{
		double NextTrace = 0.0;
		// TC_SIM_TRACE may carry the stride in seconds.
		const double RequestedStride = FCString::Atod(*FPlatformMisc::GetEnvironmentVariable(TEXT("TC_SIM_TRACE")));
		const double TraceStepSeconds = RequestedStride > 0.0 ? RequestedStride : 0.5;
		FScopedCVar Cruise(TEXT("net.CongestionControl.CruiseGain"), Sender.CruiseGain);
		FScopedCVar Probe(TEXT("net.CongestionControl.ProbeGain"), Sender.ProbeGain);

		FCongestionController Controller(FName("Sim"), FName("SimConnection"), UE::Net::FConnectionHandle(1), /*NetTraceId*/ 0, StartTime);
		double LastIntervalStart = Util::IntervalStart(Controller);
		uint32 AckedSinceBoundary = 0;
		FRandomStream Random(1234);
		FCoDel CoDel;

		std::deque<FPacket> Queue;
		uint32 QueueBytes = 0;
		double TransmitBudgetBytes = 0.0;
		std::deque<TPair<double, FPacket>> InTransit; // departure from the bottleneck -> arrival at the receiver
		std::deque<FAck> Acks;
		uint64 NextId = 1;
		uint64 ReceiverNextExpected = 1;

		FResult Result;
		TArray<double> Sojourns;
		double DeliveredBytes = 0.0;
		double InFlightSum = 0.0;
		int32 Ticks = 0;
		double NextTick = 0.0;
		double NextPacedSend = 0.0;
		double OracleBudgetBytes = 0.0;
		int32 PacedSentThisTick = 0;

		for (double T = 0.0; T < DurationSeconds; T += StepSeconds)
		{
			const double Now = StartTime + T;
			const bool bMeasuring = T >= WarmupSeconds;

			if (bTrace && T >= NextTrace)
			{
				NextTrace += TraceStepSeconds;
				std::printf("trace t=%5.1f %s%s cap=%6.0f rate=%7.0f minRTT=%4.0f srtt=%4.0f inflight=%6u queue=%6u\n", T,
					Util::InStartup(Controller) ? "S" : "-", Util::ProbingBandwidth(Controller) ? "P" : "-",
					static_cast<double>(Util::BDPCap(Controller).Get(0)), Util::DeliveryRate(Controller).GetBytesPerSecond().Get(0.0),
					Util::RTT(Controller).GetMinRTT().GetTotalMilliseconds(), Util::RTT(Controller).GetSmoothedRoundTripTime().GetTotalMilliseconds(),
					static_cast<uint32>(QueueBytes + (InTransit.size() + Acks.size()) * PacketBytes), QueueBytes);
			}

			// Acknowledgements are processed once per tick with the tick's time, as UNetConnection does in TickDispatch.
			const bool bSenderTick = T >= NextTick;
			if (bSenderTick && Sender.bController)
			{
				Controller.OnFlushEnd(Now); // UNetConnection::Tick: after the previous tick's sends, which a paced sender spreads to here, before this tick's acks.
			}
			while (bSenderTick && !Acks.empty() && Acks.front().ArrivesAt <= Now)
			{
				const FAck& Ack = Acks.front();
				if (Sender.bController)
				{
					AckedSinceBoundary += PacketBytes;
					for (const uint64 Nak : Ack.Naks)
					{
						Controller.OnNak(FPacketId(Nak), Now);
					}
					Controller.OnAck(FPacketId(Ack.Id), Now);
				}
				Acks.pop_front();
			}
			if (bTrace && Sender.bController && Util::IntervalStart(Controller) != LastIntervalStart)
			{
				std::printf("ival  t=%5.2f len=%4.2f acked=%6u -> rate=%7.0f %s%s measured=%d cwnd=%6u cap=%6u q=%3.0fms\n", T, Util::IntervalStart(Controller) - LastIntervalStart, AckedSinceBoundary,
					Util::DeliveryRate(Controller).GetBytesPerSecond().Get(0.0), Util::InStartup(Controller) ? "S" : "-", Util::ProbingBandwidth(Controller) ? "P" : "-",
					Util::SendingMeasuredPathLastInterval(Controller) ? 1 : 0, Util::Window(Controller),
					Util::BDPCap(Controller).Get(0), (Util::RTT(Controller).GetSmoothedRoundTripTime() - Util::RTT(Controller).GetMinRTT()).GetTotalMilliseconds());
				LastIntervalStart = Util::IntervalStart(Controller);
				AckedSinceBoundary = 0;
			}

			// Arrivals at the receiver, which reports the gap before each packet.
			while (!InTransit.empty() && InTransit.front().Key <= Now)
			{
				const FPacket Packet = InTransit.front().Value;
				InTransit.pop_front();
				FAck Ack;
				// Read at the next frame's start, acknowledged at that frame's end.
				const double ReceiverFrameEnd = StartTime + (FMath::CeilToDouble(T / ReceiverFrameSeconds) + 1.0) * ReceiverFrameSeconds;
				Ack.ArrivesAt = ReceiverFrameEnd + Pipe.OneWayDelaySeconds;
				Ack.Id = Packet.Id;
				for (uint64 Missing = ReceiverNextExpected; Missing < Packet.Id; ++Missing)
				{
					Ack.Naks.Add(Missing);
				}
				ReceiverNextExpected = Packet.Id + 1;
				Acks.push_back(MoveTemp(Ack));
				if (bMeasuring)
				{
					DeliveredBytes += PacketBytes;
				}
			}

			// The bottleneck drains at its rate into the propagation delay.
			TransmitBudgetBytes += Pipe.RateBytesPerSecond * StepSeconds;
			while (!Queue.empty() && TransmitBudgetBytes >= PacketBytes)
			{
				TransmitBudgetBytes -= PacketBytes;
				const FPacket Packet = Queue.front();
				Queue.pop_front();
				QueueBytes -= PacketBytes;

				const double Sojourn = Now - Packet.EnqueuedAt;
				bool bDrop = Pipe.RandomLoss > 0.0 && Random.FRand() < Pipe.RandomLoss;
				if (Pipe.bCoDel && CoDel.ShouldDrop(Now, Sojourn, QueueBytes))
				{
					bDrop = true;
					TransmitBudgetBytes += PacketBytes; // dropped at dequeue, so no link time is spent
				}
				if (bDrop)
				{
					if (bMeasuring) { ++Result.Drops; }
					continue;
				}
				if (bMeasuring)
				{
					Sojourns.Add(Sojourn * 1000.0);
				}
				InTransit.emplace_back(Now + Pipe.OneWayDelaySeconds, Packet);
			}
			if (Queue.empty())
			{
				TransmitBudgetBytes = FMath::Min(TransmitBudgetBytes, static_cast<double>(PacketBytes)); // an idle link banks at most one packet
			}

			auto InFlightPackets = [&]() { return QueueBytes / PacketBytes + InTransit.size() + Acks.size(); };
			auto TrySend = [&]() -> bool
			{
				if (Sender.bController && Controller.BytesAvailable(Now) < PacketBytes)
				{
					return false;
				}
				if (Sender.MaxInFlightPackets > 0 && InFlightPackets() >= static_cast<uint32>(Sender.MaxInFlightPackets))
				{
					return false;
				}
				const FPacket Packet{NextId++, Now};
				if (Sender.bController)
				{
					Controller.OnSend(FPacketId(Packet.Id), PacketBytes, /*bContainsData*/ true, Now);
				}
				if (Pipe.BufferBytes > 0 && QueueBytes + PacketBytes > Pipe.BufferBytes)
				{
					if (bMeasuring) { ++Result.Drops; } // drop-tail: sent, so the sender still hears a NAK
					return true;
				}
				Queue.push_back(Packet);
				QueueBytes += PacketBytes;
				return true;
			};
			if (Sender.bOracle)
			{
				// In flight counts bytes on the path, not acknowledgements waiting on a frame. The budget is fractional so the step does not round the
				// rate down, and accrues only while there is room, so no burst follows a full path.
				const double BDPBytes = Pipe.RateBytesPerSecond * 2.0 * Pipe.OneWayDelaySeconds;
				double InFlight = static_cast<double>(QueueBytes) + InTransit.size() * PacketBytes;
				if (InFlight + PacketBytes <= BDPBytes)
				{
					OracleBudgetBytes += Pipe.RateBytesPerSecond * StepSeconds;
				}
				while (OracleBudgetBytes >= PacketBytes && InFlight + PacketBytes <= BDPBytes)
				{
					OracleBudgetBytes -= PacketBytes;
					InFlight += PacketBytes;
					TrySend();
				}
			}
			else if (Sender.bPaced && PacedSentThisTick < Sender.MaxPacketsPerTick && T >= NextPacedSend)
			{
				NextPacedSend += TickSeconds / Sender.MaxPacketsPerTick;
				if (TrySend()) { ++PacedSentThisTick; }
				if (Sender.bController && PacedSentThisTick == Sender.MaxPacketsPerTick)
				{
					Controller.OnFlushEnd(Now); // the pacer's last send of the tick is its flush end
				}
			}
			if (T >= NextTick)
			{
				NextTick += TickSeconds;
				PacedSentThisTick = 0;
				if (!Sender.bOracle)
				{
					NextPacedSend = T; // the paced sender spreads this tick's packets from here
				}
				for (int32 Index = 0; Index < ((Sender.bPaced || Sender.bOracle) ? 0 : Sender.MaxPacketsPerTick); ++Index)
				{
					if (!TrySend()) { break; }
				}
				if (bMeasuring)
				{
					++Ticks;
					if (Sender.bController)
					{
						++Result.LimiterTicks.FindOrAdd(LimiterChar(Controller.GetSendAllowance(Now).Limiter));
						Result.ProbeTicks += Util::ProbingBandwidth(Controller) ? 1 : 0;
						Result.CapMeanBytes += Util::BDPCap(Controller).Get(0);
						if (!Util::ProbingBandwidth(Controller))
						{
							Result.CruiseInFlightMeanBytes += static_cast<double>(InFlightPackets()) * PacketBytes;
						}
					}
					InFlightSum += static_cast<double>(InFlightPackets()) * PacketBytes; // acks in transit included, as the sender counts it
				}
			}
		}

		if (Sender.bController)
		{
			Result.MinRTTMs = Util::RTT(Controller).GetMinRTT().GetTotalMilliseconds();
			Result.SRTTMs = Util::RTT(Controller).GetSmoothedRoundTripTime().GetTotalMilliseconds();
			Result.RateBytesPerSecond = Util::DeliveryRate(Controller).GetBytesPerSecond().Get(0.0);
			Result.CapMeanBytes /= FMath::Max(1, Ticks);
			Result.CruiseInFlightMeanBytes /= FMath::Max(1, Ticks - Result.ProbeTicks);
		}
		const double Measured = DurationSeconds - WarmupSeconds;
		Result.ThroughputBytesPerSecond = DeliveredBytes / Measured;
		Result.InFlightMeanBytes = Ticks > 0 ? InFlightSum / Ticks : 0.0;
		if (Sojourns.Num() > 0)
		{
			Sojourns.Sort();
			double Sum = 0.0;
			for (const double S : Sojourns) { Sum += S; }
			Result.QueueMeanMs = Sum / Sojourns.Num();
			auto Pct = [&](const double P) { return Sojourns[FMath::Clamp(static_cast<int32>(P * (Sojourns.Num() - 1)), 0, Sojourns.Num() - 1)]; };
			Result.QueueP50Ms = Pct(0.5);
			Result.QueueP90Ms = Pct(0.9);
			Result.QueueP99Ms = Pct(0.99);
		}
		return Result;
	}
}

TEST_CASE("Net::TrafficControl::Simulation", "[Net][TrafficControl][Sim]")
{
	// 1 Mbit/s at 100 ms one-way: MinRTT 200 ms, BDP 25 kB. The 8-packet sender asks for ~245 kB/s, so it saturates the slower pipes.
	constexpr double Rate = 125000.0;
	constexpr double Delay = 0.1;
	const FPipe Pipes[] = {
		{"deep FIFO 1 MiB", Rate, Delay, 1048576, false, 0.0},
		{"shallow FIFO 0.3 BDP", Rate, Delay, 7500, false, 0.0},
		{"CoDel", Rate, Delay, 1048576, true, 0.0},
		{"deep FIFO + 1% loss", Rate, Delay, 1048576, false, 0.01},
		{"10 Mbit/s 15 ms, deep", 1250000.0, 0.015, 1048576, false, 0.0},
		{"500 kbit/s 100 ms, 8 BDP", 62500.0, 0.1, 100000, false, 0.0}, // the live tests' shaped path; the 3-packet sender saturates it too
	};

	const TArray<FSender> Senders = {
		{"no controller, unbounded", false, 0.0f, 8},
		{"no controller, 256-pkt window", false, 0.0f, 8, false, false, 256},
		{"oracle: paced at R, in-flight BDP", false, 0.0f, 8, false, true},
		{"CUBIC, no cap", true, 0.0f, 8},
		{"CUBIC + cap 1.2 / probe 1.25", true, 1.2f, 8},
		{"CUBIC + cap 1.2 / probe 1.25, paced", true, 1.2f, 8, true},
		{"CUBIC + cap 1.2 / probe 1.25, 3 pkt/tick", true, 1.2f, 3}, // Iris's per-tick allowance for ordinary objects
	};

	std::printf("\n%-24s %-30s %7s %6s %6s %6s %6s %6s %8s  %-20s %6s %6s %7s %6s %s\n", "pipe", "sender", "kB/s", "q mean", "q p50", "q p90", "q p99", "drops", "inflight", "limiter %", "minRTT", "SRTT", "rate", "cap kB", "cruise kB  probe %");
	// TC_SIM_TRACE_SENDER names the row to trace; the default is the capped bursting sender.
	FString TraceSender = FPlatformMisc::GetEnvironmentVariable(TEXT("TC_SIM_TRACE_SENDER"));
	if (TraceSender.IsEmpty()) { TraceSender = TEXT("CUBIC + cap 1.2 / probe 1.25"); }
	for (const FPipe& Pipe : Pipes)
	{
		double OracleThroughput = 0.0;
		for (const FSender& Sender : Senders)
		{
			const bool bTrace = !FPlatformMisc::GetEnvironmentVariable(TEXT("TC_SIM_TRACE")).IsEmpty()
				&& &Pipe == &Pipes[FMath::Clamp<int32>(FCString::Atoi(*FPlatformMisc::GetEnvironmentVariable(TEXT("TC_SIM_TRACE_PIPE"))), 0, UE_ARRAY_COUNT(Pipes) - 1)] && FCStringAnsi::Strcmp(Sender.Name, TCHAR_TO_UTF8(*TraceSender)) == 0;
			const FResult R = Simulate(Pipe, Sender, /*Duration*/ 60.0, /*Warmup*/ 15.0, bTrace);
			if (Sender.bOracle) { OracleThroughput = R.ThroughputBytesPerSecond; }
			FString Limiters;
			int32 Total = 0;
			for (const auto& Pair : R.LimiterTicks) { Total += Pair.Value; }
			for (const char Key : {'W', 'B', 'L', 'R', 'P'})
			{
				if (const int32* Count = R.LimiterTicks.Find(Key))
				{
					Limiters.AppendChar(static_cast<TCHAR>(Key));
					Limiters += FString::FromInt(FMath::RoundToInt(100.0 * *Count / FMath::Max(1, Total)));
					Limiters += TEXT(" ");
				}
			}
			std::printf("%-24s %-30s %7.1f %6.0f %6.0f %6.0f %6.0f %6u %8.0f  %-20s %6.0f %6.0f %7.1f %6.1f %6.1f  %d\n", Pipe.Name, Sender.Name,
				R.ThroughputBytesPerSecond / 1000.0, R.QueueMeanMs, R.QueueP50Ms, R.QueueP90Ms, R.QueueP99Ms, R.Drops, R.InFlightMeanBytes / 1000.0,
				TCHAR_TO_UTF8(*Limiters), R.MinRTTMs, R.SRTTMs, R.RateBytesPerSecond / 1000.0, R.CapMeanBytes / 1000.0, R.CruiseInFlightMeanBytes / 1000.0,
				static_cast<int32>(FMath::RoundToInt(100.0 * R.ProbeTicks / FMath::Max(1, Total))));

			CHECK(R.ThroughputBytesPerSecond <= Pipe.RateBytesPerSecond * 1.01);
			// On a saturated bloated or AQM path a capped controller keeps within 15% of the oracle's throughput with a p99 queue well under the
			// round trip. Demand-limited rows and the random-loss pipe are excluded, since the oracle ignores loss and demand.
			const double PipeBDPBytes = Pipe.RateBytesPerSecond * 2.0 * Pipe.OneWayDelaySeconds;
			const bool bBloated = Pipe.BufferBytes == 0 || Pipe.BufferBytes >= 8.0 * PipeBDPBytes;
			const bool bSaturatedCleanPipe = bBloated && Pipe.RandomLoss == 0.0 && Pipe.RateBytesPerSecond < 200000.0;
			const bool bDemandExceedsLink = Sender.MaxPacketsPerTick * PacketBytes / TickSeconds > Pipe.RateBytesPerSecond;
			if (bSaturatedCleanPipe && bDemandExceedsLink && Sender.bController && Sender.CruiseGain > 0.0f)
			{
				REQUIRE(OracleThroughput > 0.0); // the oracle row runs first
				CHECK(R.ThroughputBytesPerSecond >= 0.85 * OracleThroughput);
				CHECK(R.QueueP99Ms < 1500.0 * Pipe.OneWayDelaySeconds); // three quarters of the round trip: the standing queue plus a probe's quarter
			}
			if (Pipe.BufferBytes > 0 && !Pipe.bCoDel)
			{
				CHECK(R.QueueP99Ms <= Pipe.BufferBytes / Pipe.RateBytesPerSecond * 1000.0 + 1.0);
			}
		}
		std::printf("\n");
	}
}
