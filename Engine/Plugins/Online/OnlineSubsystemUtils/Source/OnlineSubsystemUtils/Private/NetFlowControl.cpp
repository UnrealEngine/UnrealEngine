// Copyright Epic Games, Inc. All Rights Reserved.

#include "NetFlowControl.h"

#include "Containers/CircularQueue.h"
#include "Engine/NetConnection.h"
#include "HAL/IConsoleManager.h"
#include "IpNetDriver.h"
#include "Performance/EnginePerformanceTargets.h"
#include "Templates/UniquePtr.h"

#include <inttypes.h>

#if UE_BUILD_SHIPPING
# define LOG_NET_FLOW_CONTROL_MAX_LOG_LEVEL Verbose
#else
# define LOG_NET_FLOW_CONTROL_MAX_LOG_LEVEL VeryVerbose
#endif

DEFINE_LOG_CATEGORY_STATIC(LogNetFlowControl, Log, LOG_NET_FLOW_CONTROL_MAX_LOG_LEVEL);
#undef LOG_NET_FLOW_CONTROL_MAX_LOG_LEVEL

// Flow control requires packet timestamps. The following CVars must be set:
// - net.IpNetDriverUseReceiveThread=1
// - net.UseRecvMulti=1
// - net.UseRecvTimestamps=1

// Flow control algorithms:
// - None: Deliver everything that arrives, every frame. Chance of overload (hitching).
// - TargetDuration: Aggressive, drop all packets that sat in the queue longer than the target duration (typically 33 ms). Best for maintaining good
//   framerates and low latency. Easy to understand & tune.
// - CoDel: Balanced flow control that allows some buffering and permits brief hitching. Attempts to maintain low latency overall without harming
//   throughput. CoDel is a widely deployed general purpose algorithm that's adept at managing mixed protocols including TCP.
static TAutoConsoleVariable<FString> CVarFlowControlType(
	TEXT("net.FlowControlType"),
	FString("None"),
	TEXT("Flow control algorithm to use for ingress (incoming) network traffic. Supported values: \"None\", \"TargetDuration\", \"CoDel\""));

static TAutoConsoleVariable<int32> CVarMinPacketsToDeliver(
	TEXT("net.FlowControl.MinPacketsToDeliver"),
	1,
	TEXT("Minimum number of queued packets to deliver per call (if available)."));

static TAutoConsoleVariable<int32> CVarTargetDurationFlowControlTargetDurationMilliseconds(
	TEXT("net.TargetDurationFlowControl.TargetDurationMilliseconds"),
	-1,
	TEXT("How long packets may be queued before being dropped as too stale. When negative, uses the default target frame duration (typically 33 ms)."));

// TARGET latency for the queue before dropping packets, when non-negative.
// RFC 8289 recommends 5-10% of the round-trip time, or 5 ms. Linux tc-codel(8) defaults to 5 ms. However when the receive queue is polled only on
// game thread tick (typical use), the TARGET should be higher to account for the fixed tick period's effect on each packet's sojourn.
// By default, when negative, a generic performance target will be used, typically 33 ms.
static TAutoConsoleVariable<int32> CVarCoDelTargetMilliseconds(
	TEXT("net.CoDel.TargetMilliseconds"),
	-1,
	TEXT("TARGET queue length milliseconds for CoDel flow control algorithm. Should account for game thread tick period."));

// INTERVAL within which to consider queue times, and to give senders time to adapt to backpressure, when non-negative.
// RFC recommended value is 95th–99th percentile round-trip-time (RTT) for static configuration, or dynamically adjusting down to real measured RTT.
// RFC 8289 recommends 100 ms for internet traffic. Linux tc-codel(8) also uses 100 ms for its default interval.
static TAutoConsoleVariable<int32> CVarCoDelIntervalMilliseconds(
	TEXT("net.CoDel.IntervalMilliseconds"),
	100,
	TEXT("Sample window (INTERVAL) milliseconds for CoDel flow control algorithm."));

namespace UE::Net
{
	TUniquePtr<IIngressFlowControl> MakeIngressFlowController()
	{
		static const FString CoDel("CoDel");
		static const FString TargetDuration("TargetDuration");

		// Local string copy for thread safety
		const FString ConfiguredController = CVarFlowControlType.GetValueOnAnyThread();

		return ConfiguredController.Equals(CoDel, ESearchCase::IgnoreCase)
			? TUniquePtr<IIngressFlowControl>(MakeUnique<FCoDelFlowControl>())
			: ConfiguredController.Equals(TargetDuration, ESearchCase::IgnoreCase)
			? TUniquePtr<IIngressFlowControl>(MakeUnique<FTargetDurationFlowControl>())
			: nullptr;
	}

	FIngressFlowControlBase::FIngressFlowControlBase()
	{
		if (const int32 ConfigMinPacketsToDeliver = CVarMinPacketsToDeliver.GetValueOnAnyThread();
			ConfigMinPacketsToDeliver >= 0)
		{
			MinPacketsToDeliver = static_cast<uint32>(ConfigMinPacketsToDeliver);
		}
	}

	FTargetDurationFlowControl::FTargetDurationFlowControl()
		: FTargetDurationFlowControl(FTimespan::FromMilliseconds(FEnginePerformanceTargets::GetTargetFrameTimeThresholdMS()))
	{}

	FTargetDurationFlowControl::FTargetDurationFlowControl(const FTimespan InTargetDuration)
		: TargetDuration(InTargetDuration)
	{
		if (const int32 ConfigTargetDurationMilliseconds = CVarTargetDurationFlowControlTargetDurationMilliseconds.GetValueOnAnyThread();
			ConfigTargetDurationMilliseconds > 0)
		{
			TargetDuration = FTimespan::FromMilliseconds(ConfigTargetDurationMilliseconds);
		}

		UE_LOGF(LogNetFlowControl, Verbose, "Initializing TargetDuration flow control with target %.0f ms", TargetDuration.GetTotalMilliseconds());
	}

	void FTargetDurationFlowControl::ApplyFlowControl(TCircularQueue<FReceivedPacket>& Queue)
	{
		uint32 DroppedPacketCount = 0;

		while (Queue.Count() > GetMinPacketsToDeliver())
		{
			const FReceivedPacket* Packet = Queue.Peek();
			if (!Packet)
			{
				break;
			}

			const FTimespan SojournDuration = Packet->GetSojournDuration();
			if (SojournDuration <= TargetDuration)
			{
				// OK, arrived within the last target duration
				break;
			}

			UE_LOGF(
				LogNetFlowControl,
				VeryVerbose,
				"Dropping packet with sojourn duration %.0f ms (exceeds target duration %2.0f ms)",
				SojournDuration.GetTotalMilliseconds(),
				TargetDuration.GetTotalMilliseconds());

			Queue.Dequeue();
			++DroppedPacketCount;
		}

		if (DroppedPacketCount > 0)
		{
			UE_LOGF(
				LogNetFlowControl,
				Verbose,
				"Dropped %" PRIu32 " packets that were more than %.0f ms old",
				DroppedPacketCount,
				TargetDuration.GetTotalMilliseconds());
		}
	}

	/* static */ const FTimespan FCoDelFlowControl::DefaultTarget = FTimespan::FromMilliseconds(5);
	/* static */ const FTimespan FCoDelFlowControl::DefaultInterval = FTimespan::FromMilliseconds(100);

	FCoDelFlowControl::FCoDelFlowControl()
		: FCoDelFlowControl(FTimespan::FromMilliseconds(FEnginePerformanceTargets::GetTargetFrameTimeThresholdMS()))
	{}

	FCoDelFlowControl::FCoDelFlowControl(const FTimespan InTarget)
		: Target(InTarget)
		, Interval(DefaultInterval)
	{
		if (const int32 ConfigTargetMilliseconds = CVarCoDelTargetMilliseconds.GetValueOnAnyThread();
			ConfigTargetMilliseconds > -1)
		{
			Target = FTimespan::FromMilliseconds(ConfigTargetMilliseconds);
		}

		if (const int32 ConfigIntervalMilliseconds = CVarCoDelIntervalMilliseconds.GetValueOnAnyThread();
			ConfigIntervalMilliseconds > -1)
		{
			Interval = FTimespan::FromMilliseconds(ConfigIntervalMilliseconds);
		}

		UE_LOGF(
			LogNetFlowControl,
			Verbose,
			"Initializing CoDel flow control with Target %.0f ms, Interval %.0f ms",
			Target.GetTotalMilliseconds(),
			Interval.GetTotalMilliseconds());
	}

	// RFC 8289 § 5.5 dequeue()
	void FCoDelFlowControl::ApplyFlowControl(TCircularQueue<UE::Net::FReceivedPacket>& Queue)
	{
		const uint32 InitialQueueSize = Queue.Count();
		if (InitialQueueSize == 0)
		{
			// Empty queue; receiver is keeping up.
			FirstAboveTimeUTC = FDateTime();
			return;
		}

		const double PlatformTimeNow = FPlatformTime::Seconds(); // Existing packet clock (double-based).
		const FDateTime NowUTC = FDateTime::UtcNow(); // CoDel clock (integer-based).

		const FReceivedPacket* Packet = Queue.Peek();

		bool bOkToDrop = IsOkToDrop(GetSojournDuration(*Packet, PlatformTimeNow), NowUTC, Queue.Count());
		if (bDropping)
		{
			if (!bOkToDrop)
			{
				// Sojourn time below TARGET - leave drop state.
				bDropping = false;
			}

			// Drop packet(s) and determine next drop time.
			while (NowUTC >= NextDropUTC && bDropping)
			{
				DropPacket(Queue);
				Packet = Queue.Peek();
				if (!Packet)
				{
					break;
				}
				bOkToDrop = IsOkToDrop(GetSojournDuration(*Packet, PlatformTimeNow), NowUTC, Queue.Count());
				if (!bOkToDrop)
				{
					// Leave drop state
					bDropping = false;
				}
				else
				{
					// Schedule next drop
					NextDropUTC = GetNextDropTimeUTC(NowUTC, DropCount);
				}
			}
		}
		else if (bOkToDrop)
		{
			// Not in drop state yet, but the latest packet is droppable so sojourn duration has exceeded TARGET for INTERVAL and it's time to start
			// dropping packets.
			DropPacket(Queue);
			bDropping = true;

			// If the last drop state was recent, assume its drop rate is a good approximation to start the new drop rate.
			DropCount = (DropCount > LastDropCount && NowUTC - NextDropUTC < 16 * Interval) ? DropCount - LastDropCount : 1;
			NextDropUTC = GetNextDropTimeUTC(NowUTC, DropCount);
			LastDropCount = DropCount;
		}
	}

	FTimespan FCoDelFlowControl::GetSojournDuration(const UE::Net::FReceivedPacket& Packet, const double PlatformTimeNow) const
	{
		const FTimespan SojournDuration = Packet.GetSojournDuration(PlatformTimeNow);

		UE_LOGF(
			LogNetFlowControl,
			VeryVerbose,
			"Packet sojourn duration: %3.0f ms (target: %.0f ms)",
			SojournDuration.GetTotalMilliseconds(),
			Target.GetTotalMilliseconds());

		return SojournDuration;
	}

	// RFC 8289 § 5.6 control_law()
	FDateTime FCoDelFlowControl::GetNextDropTimeUTC(const FDateTime NowUTC, const uint32 Count) const
	{
		return NowUTC + Interval * FMath::InvSqrtEst(static_cast<float>(Count));
	}

	// RFC 8289 § 5.6 dodequeue()
	bool FCoDelFlowControl::IsOkToDrop(const FTimespan Sojourn, const FDateTime NowUTC, const uint32 QueuedPacketCount)
	{
		// Deviation from Standard CoDel: Standard dodequeue() matches either when Sojoun < Target (same) or bytes in queue < MTU.
		// Since the packet queue does not expose total bytes queued in a thread-safe manner, the queued packet count is used instead.
		if (Sojourn < Target || QueuedPacketCount <= GetMinPacketsToDeliver())
		{
			// At least one packet met TARGET or buffer is small; queue is good.
			FirstAboveTimeUTC = FDateTime();
			return false;
		}

		if (FirstAboveTimeUTC == FDateTime())
		{
			// Just went above from below. Will consider dropping after INTERVAL.
			FirstAboveTimeUTC = NowUTC + Interval;
		}
		else if (NowUTC >= FirstAboveTimeUTC)
		{
			// Queue has been longer than TARGET for INTERVAL, time to start dropping packets.
			return true;
		}

		return false;
	}

	void FCoDelFlowControl::DropPacket(TCircularQueue<UE::Net::FReceivedPacket>& Queue)
	{
		UE_LOGF(LogNetFlowControl, Verbose, "Dropping packet due to flow control");
		Queue.Dequeue();
		++DropCount;
	}

} // namespace UE::Net
