// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "Math/RandomStream.h"
#include "SLoPS/SLoPSTypes.h"

namespace UE::SLoPS::Tests
{
	/**
	 * Fluid model of one bottleneck on the DS -> client path. Used by the SLoPS algorithm tests only.
	 * Cross traffic uses C - A of the bottleneck. A probe stream at rate R adds (R - A) * T bytes to the queue
	 * for each packet, so the one-way delay grows by max(0, R - A) * T / C per packet. When R <= A the queue stays empty.
	 * The queue starts empty for each stream, because the real sender idles for max(RTT, 9V) between streams.
	 */
	class FSLoPSFluidPathModel
	{
	public:
		double CapacityBytesPerSecond = 15000000.0;   // C: 120 Mbit/s
		double AvailableBytesPerSecond = 2500000.0;   // A: 20 Mbit/s
		double AvailableJitterBytesPerSecond = 0.0;   // If > 0, each stream draws A from [A - J, A + J]
		double BaseDelayUs = 20000.0;
		double NoiseSigmaUs = 10.0;
		double SpikeProbability = 0.01;               // Chance that one packet is delayed by SpikeUs
		double SpikeUs = 500.0;
		int64 ClockOffsetUs = 0;                      // Receiver clock minus sender clock
		double ReceiveCoalescingUs = 0.0;             // If > 0, the receiver timestamps packets in batches of this length

		explicit FSLoPSFluidPathModel(int32 Seed)
			: Random(Seed)
		{
		}

		void Send(const FSLoPSStreamParams& Params, FSLoPSStreamRecord& Record)
		{
			Record.Reset(Params);

			const double PeriodUs = Params.PeriodSeconds * 1e6;
			const double SentRate = Params.PacketBytes / Params.PeriodSeconds;

			double Available = AvailableBytesPerSecond;
			if (AvailableJitterBytesPerSecond > 0.0)
			{
				Available = FMath::Max(1.0, Available + (2.0 * Random.GetFraction() - 1.0) * AvailableJitterBytesPerSecond);
			}

			const double QueueGrowthUs = FMath::Max(0.0, SentRate - Available) * Params.PeriodSeconds / CapacityBytesPerSecond * 1e6;

			for (int32 SeqNum = 0; SeqNum < Params.NumPackets; ++SeqNum)
			{
				const double SendUs = NextStreamStartUs + SeqNum * PeriodUs;
				double DelayUs = BaseDelayUs + SeqNum * QueueGrowthUs + Gaussian() * NoiseSigmaUs;
				if (Random.GetFraction() < SpikeProbability)
				{
					DelayUs += SpikeUs;
				}

				const int64 SenderUs = FMath::RoundToInt64(SendUs);

				double ReceiveUs = SendUs + FMath::Max(DelayUs, 0.0);
				if (ReceiveCoalescingUs > 0.0)
				{
					// The network card raises one interrupt per window, so every packet in it gets the same time
					ReceiveUs = FMath::CeilToDouble(ReceiveUs / ReceiveCoalescingUs) * ReceiveCoalescingUs;
				}

				// The offset is added after rounding, so a clock offset changes every OWD by exactly the same amount
				Record.Packets.Emplace(static_cast<uint16>(SeqNum), SenderUs, FMath::RoundToInt64(ReceiveUs) + ClockOffsetUs);

			}

			Record.PacketsSentReported = Params.NumPackets;

			// The next stream starts after V + 9V
			NextStreamStartUs += 10.0 * Params.GetStreamDurationSeconds() * 1e6;
		}

	private:
		double Gaussian()
		{
			// Box-Muller. 1 - GetFraction() is in (0, 1], so the log is finite.
			const double U1 = 1.0 - Random.GetFraction();
			const double U2 = Random.GetFraction();
			return FMath::Sqrt(-2.0 * FMath::Loge(U1)) * FMath::Cos(2.0 * UE_DOUBLE_PI * U2);
		}

		FRandomStream Random;
		double NextStreamStartUs = 1000000.0;
	};
}

#endif //WITH_DEV_AUTOMATION_TESTS
