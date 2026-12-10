// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
	// The controller with the connection's round-trip tracker.
	using FCongestionController = UE::Net::FTestCongestionController;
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

	// A join: light traffic, at most one stray loss, then a backlog. Null for continuous demand.
	struct FDemand
	{
		double QuietSeconds;         // the light phase
		double QuietIntervalSeconds; // one packet per this during it
		double LoneLossAtSeconds;    // the first packet dequeued after this is dropped, once; negative for none
		uint32 BurstBytes;           // offered at QuietSeconds
		uint32 InitialBurstBytes = 0; // offered at the start, before the quiet phase
		// The receiver's frame runs long on a schedule once the burst is offered; packets arriving during it are read, and acknowledged, when it ends.
		double HitchEverySeconds = 0.0;
		double HitchSeconds = 0.0;
		double HitchOffsetSeconds = 0.0; // the first hitch begins this long after the burst is offered
		// A processing-bound receiver: each packet costs its frame this much, so frames run long under a burst. With a receive budget the frame
		// stops reading at the budget and the rest wait in the socket, unacknowledged, for the next frame, as MaxSecondsInReceive or the deferring
		// processing deadline does. Zero cost keeps the frame-grid receiver above.
		double ProcessingSecondsPerPacket = 0.0;
		double ReceiveBudgetSeconds = 0.0; // 0: read everything that has arrived
		double ReceiverFrameBaseSeconds = ReceiverFrameSeconds; // the frame with nothing to process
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
		double CapMaxBytes = 0.0;
		// With a demand schedule: whether startup was in force when the burst was offered, and the time from the offer until every packet of the
		// burst was acknowledged or reported lost.
		bool bStartupAtBurst = false;
		double BurstDrainSeconds = -1.0;
		// A processing-bound receiver's frames over the measured window.
		double ReceiverFrameMaxMs = 0.0;
		double ReceiverStallSeconds = 0.0; // time in frames over 250 ms
		double ReceiverQueueMaxPackets = 0.0; // the most waiting unread in the socket as a frame began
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

	static FResult Simulate(const FPipe& Pipe, const FSender& Sender, const double DurationSeconds, const double WarmupSeconds, const bool bTrace = false,
		const FDemand* Demand = nullptr)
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
		double NextQuietSend = 0.0;
		uint32 BurstRemainingBytes = Demand ? Demand->BurstBytes : 0;
		uint32 InitialRemainingBytes = Demand ? Demand->InitialBurstBytes : 0;
		uint64 BurstFirstId = 0, BurstLastId = 0;
		int32 BurstOutstanding = 0; // backlog packets sent and not yet acknowledged or reported lost
		bool bLoneLossPending = Demand && Demand->LoneLossAtSeconds >= 0.0;
		bool bBurstJudged = false;

		const bool bProcessingBound = Demand && Demand->ProcessingSecondsPerPacket > 0.0;
		std::deque<TPair<double, FPacket>> ReceiverQueue; // arrival time -> packet, unread in the socket
		double NextReceiverFrameStart = 0.0;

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
				if (Demand && BurstFirstId != 0)
				{
					for (const uint64 Nak : Ack.Naks)
					{
						if (Nak >= BurstFirstId && Nak <= BurstLastId) { --BurstOutstanding; }
					}
					if (Ack.Id >= BurstFirstId && Ack.Id <= BurstLastId) { --BurstOutstanding; }
					if (BurstRemainingBytes < PacketBytes && BurstOutstanding == 0 && Result.BurstDrainSeconds < 0.0)
					{
						Result.BurstDrainSeconds = T - Demand->QuietSeconds; // the backlog sent and answered, acknowledged or reported lost
					}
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

			// A processing-bound receiver's frame: it reads what arrived before the frame began, each packet costing its share, until the budget if
			// there is one; the frame ends after the base time plus the processing, or at the end of a scheduled hitch, and acknowledges what it read.
			if (bProcessingBound && T >= NextReceiverFrameStart)
			{
				const double FrameStart = T;
				if (bMeasuring)
				{
					Result.ReceiverQueueMaxPackets = FMath::Max(Result.ReceiverQueueMaxPackets, static_cast<double>(ReceiverQueue.size()));
				}
				double Spent = 0.0;
				TArray<uint64> Read;
				while (!ReceiverQueue.empty() && ReceiverQueue.front().Key <= FrameStart
					&& (Demand->ReceiveBudgetSeconds <= 0.0 || Spent < Demand->ReceiveBudgetSeconds))
				{
					Read.Add(ReceiverQueue.front().Value.Id);
					ReceiverQueue.pop_front();
					Spent += Demand->ProcessingSecondsPerPacket;
				}
				double FrameEnd = FrameStart + Demand->ReceiverFrameBaseSeconds + Spent;
				if (Demand->HitchEverySeconds > 0.0 && T >= Demand->QuietSeconds + Demand->HitchOffsetSeconds)
				{
					const double Phase = FMath::Fmod(T - Demand->QuietSeconds - Demand->HitchOffsetSeconds, Demand->HitchEverySeconds);
					if (Phase < Demand->HitchSeconds)
					{
						FrameEnd = FMath::Max(FrameEnd, T - Phase + Demand->HitchSeconds);
					}
				}
				for (const uint64 Id : Read)
				{
					FAck Ack;
					Ack.ArrivesAt = StartTime + FrameEnd + Pipe.OneWayDelaySeconds;
					Ack.Id = Id;
					for (uint64 Missing = ReceiverNextExpected; Missing < Id; ++Missing)
					{
						Ack.Naks.Add(Missing);
					}
					ReceiverNextExpected = Id + 1;
					Acks.push_back(MoveTemp(Ack));
				}
				if (bMeasuring)
				{
					const double FrameSeconds = FrameEnd - FrameStart;
					Result.ReceiverFrameMaxMs = FMath::Max(Result.ReceiverFrameMaxMs, FrameSeconds * 1000.0);
					if (FrameSeconds > 0.25) { Result.ReceiverStallSeconds += FrameSeconds; }
				}
				NextReceiverFrameStart = FrameEnd;
			}

			// Arrivals at the receiver, which reports the gap before each packet.
			while (!InTransit.empty() && InTransit.front().Key <= Now)
			{
				const FPacket Packet = InTransit.front().Value;
				InTransit.pop_front();
				if (bProcessingBound)
				{
					ReceiverQueue.emplace_back(T, Packet); // read, and acknowledged, by a frame
					if (bMeasuring)
					{
						DeliveredBytes += PacketBytes;
					}
					continue;
				}
				FAck Ack;
				// Read at the next frame's start, acknowledged at that frame's end.
				double ReceiverFrameEnd = StartTime + (FMath::CeilToDouble(T / ReceiverFrameSeconds) + 1.0) * ReceiverFrameSeconds;
				if (Demand && Demand->HitchEverySeconds > 0.0 && T >= Demand->QuietSeconds + Demand->HitchOffsetSeconds)
				{
					const double Phase = FMath::Fmod(T - Demand->QuietSeconds - Demand->HitchOffsetSeconds, Demand->HitchEverySeconds);
					if (Phase < Demand->HitchSeconds)
					{
						ReceiverFrameEnd = FMath::Max(ReceiverFrameEnd, Now - Phase + Demand->HitchSeconds);
					}
				}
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
				if (bLoneLossPending && T >= Demand->LoneLossAtSeconds)
				{
					bDrop = true; // the join's one stray loss
					bLoneLossPending = false;
				}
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
				bool bBurstPacket = false;
				if (Demand)
				{
					if (T < Demand->QuietSeconds && InitialRemainingBytes >= PacketBytes)
					{
						InitialRemainingBytes -= PacketBytes;
					}
					else if (T < Demand->QuietSeconds || BurstRemainingBytes < PacketBytes)
					{
						// Light traffic before the backlog, and after it so a dropped tail is reported.
						if (T < NextQuietSend) { return false; }
						NextQuietSend = T + Demand->QuietIntervalSeconds;
					}
					else
					{
						BurstRemainingBytes -= PacketBytes;
						bBurstPacket = true;
					}
				}
				const FPacket Packet{NextId++, Now};
				if (bBurstPacket)
				{
					if (BurstFirstId == 0) { BurstFirstId = Packet.Id; }
					BurstLastId = Packet.Id;
					++BurstOutstanding;
				}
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
				if (Demand && !bBurstJudged && T >= Demand->QuietSeconds)
				{
					bBurstJudged = true;
					Result.bStartupAtBurst = Sender.bController && Util::InStartup(Controller);
				}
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
						Result.CapMaxBytes = FMath::Max(Result.CapMaxBytes, static_cast<double>(Util::BDPCap(Controller).Get(0)));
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
			// On the random-loss pipe a capped controller keeps most of the link: a lone loss per round is below the threshold and tolerated. A loose
			// bound; the row's throughput is what to read.
			if (Pipe.RandomLoss > 0.0 && bDemandExceedsLink && Sender.bController && Sender.CruiseGain > 0.0f)
			{
				REQUIRE(OracleThroughput > 0.0);
				CHECK(R.ThroughputBytesPerSecond >= 0.6 * OracleThroughput);
			}
		}
		std::printf("\n");
	}
}

TEST_CASE("Net::TrafficControl::SimulationJoin", "[Net][TrafficControl][Sim]")
{
	// A connection quiet after connecting, then offered a backlog. Startup used to be over by then, ended by a stray loss or by flat intervals at
	// the floor, and the backlog ran on the cruise climb. 1 Mbit/s at 100 ms one way: MinRTT 200 ms, BDP 25 kB.
	const FPipe Pipe{"1 Mbit/s 100 ms, deep", 125000.0, 0.1, 1048576, false, 0.0};
	constexpr double Quiet = 20.0;
	constexpr uint32 Burst = 300 * PacketBytes;
	const FDemand Clean{Quiet, /*QuietIntervalSeconds*/ 0.5, /*LoneLossAtSeconds*/ -1.0, Burst};
	const FDemand StrayLoss{Quiet, /*QuietIntervalSeconds*/ 0.5, /*LoneLossAtSeconds*/ 10.0, Burst};
	// A burst, then quiet past the held estimate's five minutes, then a burst: startup begins again with the estimate's expiry.
	const FDemand LongQuiet{330.0, /*QuietIntervalSeconds*/ 0.5, /*LoneLossAtSeconds*/ -1.0, Burst, /*InitialBurstBytes*/ Burst};
	// A client hitching while it loads: a 300 ms frame every 1, 2 or 3 s through the burst.
	const FDemand Hitching1{Quiet, /*QuietIntervalSeconds*/ 0.5, /*LoneLossAtSeconds*/ -1.0, Burst, 0, /*HitchEverySeconds*/ 1.0, /*HitchSeconds*/ 0.3};
	const FDemand Hitching2{Quiet, /*QuietIntervalSeconds*/ 0.5, /*LoneLossAtSeconds*/ -1.0, Burst, 0, /*HitchEverySeconds*/ 2.0, /*HitchSeconds*/ 0.3};
	const FDemand Hitching3{Quiet, /*QuietIntervalSeconds*/ 0.5, /*LoneLossAtSeconds*/ -1.0, Burst, 0, /*HitchEverySeconds*/ 3.0, /*HitchSeconds*/ 0.3};
	// A run of long frames: 300 ms every 600 ms from a second into the burst, as the weakest clients load.
	const FDemand HitchRun{Quiet, /*QuietIntervalSeconds*/ 0.5, /*LoneLossAtSeconds*/ -1.0, Burst, 0, /*HitchEverySeconds*/ 0.6, /*HitchSeconds*/ 0.3, /*HitchOffsetSeconds*/ 1.0};
	// A single long run: the receiver reads nothing for 3 s, starting a second into the burst.
	const FDemand Stall{Quiet, /*QuietIntervalSeconds*/ 0.5, /*LoneLossAtSeconds*/ -1.0, Burst, 0, /*HitchEverySeconds*/ 1000.0, /*HitchSeconds*/ 3.0, /*HitchOffsetSeconds*/ 1.0};

	std::printf("\n%-30s %-24s %4s %8s %8s %8s %8s\n", "sender", "join", "/tick", "drain s", "startup", "cap max", "q p99");
	for (const int32 PacketsPerTick : {8, 3})
	{
		const FSender Reference{"no controller", false, 0.0f, PacketsPerTick};
		const FSender Capped{"CUBIC + cap 1.2 / probe 1.25", true, 1.2f, PacketsPerTick};
		auto Run = [&](const FSender& Sender, const FDemand& Demand, const char* Join)
		{
			const FResult R = Simulate(Pipe, Sender, Demand.QuietSeconds + 20.0, Demand.QuietSeconds, false, &Demand);
			std::printf("%-30s %-24s %4d %8.2f %8s %8.1f %8.0f\n", Sender.Name, Join, PacketsPerTick, R.BurstDrainSeconds, R.bStartupAtBurst ? "yes" : "no",
				R.CapMaxBytes / 1000.0, R.QueueP99Ms);
			REQUIRE(R.BurstDrainSeconds > 0.0);
			return R;
		};

		// A quiet join leaves startup in force, and the ramp from the floor costs the burst little against an uncontrolled sender.
		const FResult Uncontrolled = Run(Reference, Clean, "clean");
		const FResult R = Run(Capped, Clean, "clean");
		CHECK(R.bStartupAtBurst);
		CHECK(R.BurstDrainSeconds <= 1.3 * Uncontrolled.BurstDrainSeconds);

		// One stray loss in the quiet phase is a lone loss on a quiet path, tolerated: startup stays in force and the cap doubles past the cruise
		// cap of 1.2 x BDP within the burst. Ended by the loss, it would crawl to about the BDP.
		const FResult Lossy = Run(Capped, StrayLoss, "one stray loss");
		CHECK(Lossy.bStartupAtBurst);
		CHECK(Lossy.CapMaxBytes >= 1.3 * Pipe.RateBytesPerSecond * 2.0 * Pipe.OneWayDelaySeconds);

		if (PacketsPerTick == 8)
		{
			// A hitching client holds its acknowledgements; the uncontrolled sender does not notice, and the capped one must stay within a third of it
			// whatever the spacing, by sending through each silence on the strength of the last. The first silence is always paid for.
			const FResult UncontrolledHitching = Run(Reference, Hitching2, "hitching client, 2 s");
			for (const FDemand* Hitching : {&Hitching1, &Hitching2, &Hitching3})
			{
				const char* Label = Hitching == &Hitching1 ? "hitching client, 1 s" : (Hitching == &Hitching2 ? "hitching client, 2 s" : "hitching client, 3 s");
				const FResult Hitched = Run(Capped, *Hitching, Label);
				CHECK(Hitched.BurstDrainSeconds <= 1.3 * UncontrolledHitching.BurstDrainSeconds);
			}

			// A multi-second stall holds the whole flight unacknowledged; the controller waits it out and finishes the backlog within a third of the
			// uncontrolled sender's time plus the stall, without the stall's flat interval ending startup before the path has been measured.
			const FResult Stalled = Run(Capped, Stall, "3 s stall at 1 s");
			CHECK(Stalled.BurstDrainSeconds <= 1.3 * (Uncontrolled.BurstDrainSeconds + 3.0));

			// A run of long frames halves the receiver's reading time for the rest of the burst; the controller stays within a third of the uncontrolled
			// sender under the same run, as for the single hitches.
			const FResult UncontrolledInRun = Run(Reference, HitchRun, "run: 300 ms every 600 ms");
			const FResult InRun = Run(Capped, HitchRun, "run: 300 ms every 600 ms");
			CHECK(InRun.BurstDrainSeconds <= 1.3 * UncontrolledInRun.BurstDrainSeconds);
			const FResult Expired = Run(Capped, LongQuiet, "burst, 5 min quiet");
			CHECK(Expired.bStartupAtBurst);
			CHECK(Expired.BurstDrainSeconds <= 1.3 * Uncontrolled.BurstDrainSeconds);
		}
	}
}

TEST_CASE("Net::TrafficControl::SimulationClient", "[Net][TrafficControl][Sim]")
{
	// The join against a receiver whose frames pay for every packet they read, as a slow client does during a load-in: reading
	// everything that arrived, each long frame takes in more and the next runs longer. A receive budget stops the frame at its limit and leaves
	// the rest unread, so a sender pacing to acknowledgement delay slows to the receiver's rate while an uncontrolled one fills the socket.
	const FPipe Pipe{"1 Mbit/s 100 ms, deep", 125000.0, 0.1, 1048576, false, 0.0};
	constexpr double Quiet = 20.0;
	constexpr uint32 Burst = 300 * PacketBytes;
	struct FClient { const char* Name; double CostSeconds; double BudgetSeconds; double FrameSeconds; };
	const FClient Clients[] = {
		{"5.8 ms/packet at 60 Hz, reads all", 0.0058, 0.0, 1.0 / 60.0},        // a slow client
		{"5.8 ms/packet at 60 Hz, 8 ms budget", 0.0058, 0.008, 1.0 / 60.0},    // the same with half a frame's budget
		{"8.9 ms/packet at 30 Hz, 16 ms budget", 0.0089, 0.016, 1.0 / 30.0},   // a slow 30 Hz client with MaxSecondsInReceive at half its frame
		{"2 ms/packet at 60 Hz, reads all", 0.002, 0.0, 1.0 / 60.0},           // a fast client
	};
	std::printf("\n%-36s %-30s %4s %8s %8s %9s %8s %8s\n", "client", "sender", "/tick", "drain s", "q p99", "frame max", "stall s", "unread");
	for (const int32 PacketsPerTick : {3, 6})
	{
		const FSender Reference{"no controller", false, 0.0f, PacketsPerTick};
		const FSender Capped{"CUBIC + cap 1.2 / probe 1.25", true, 1.2f, PacketsPerTick};
		for (const FClient& Client : Clients)
		{
			FDemand Demand{Quiet, /*QuietIntervalSeconds*/ 0.5, /*LoneLossAtSeconds*/ -1.0, Burst};
			Demand.ProcessingSecondsPerPacket = Client.CostSeconds;
			Demand.ReceiveBudgetSeconds = Client.BudgetSeconds;
			Demand.ReceiverFrameBaseSeconds = Client.FrameSeconds;
			FResult Results[2];
			for (int32 Index = 0; Index < 2; ++Index)
			{
				const FSender& Sender = Index == 0 ? Reference : Capped;
				const FResult R = Simulate(Pipe, Sender, Quiet + 40.0, Quiet, false, &Demand);
				Results[Index] = R;
				std::printf("%-36s %-30s %4d %8.2f %8.0f %9.0f %8.2f %8.0f\n", Client.Name, Sender.Name, PacketsPerTick, R.BurstDrainSeconds, R.QueueP99Ms,
					R.ReceiverFrameMaxMs, R.ReceiverStallSeconds, R.ReceiverQueueMaxPackets);
				if (Client.BudgetSeconds > 0.0)
				{
					// The budget bounds the frame: the base, the budget, and the packet that crossed it.
					CHECK(R.ReceiverFrameMaxMs <= (Client.FrameSeconds + Client.BudgetSeconds + Client.CostSeconds) * 1000.0 + 0.5);
				}
			}
			if (Client.BudgetSeconds > 0.0)
			{
				// What the budget is for: the unread backlog is acknowledgement delay, and a sender that paces to it keeps the backlog shorter than one
				// that does not.
				CHECK(Results[1].ReceiverQueueMaxPackets <= Results[0].ReceiverQueueMaxPackets);
			}
		}
		std::printf("\n");
	}
}
