// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <HAL/Platform.h>

#if PLATFORM_WINDOWS && STYLUSINPUT_USE_WINTAB

#include <Windows/WindowsPlatformTime.h>

namespace UE::StylusInput::Private::Wintab
{
	class FPacketStats
	{
	public:
		void NewPacket(uint32 SerialNumber)
		{
			const uint32 Timestamp = FPlatformTime::Cycles();

			if (LatestTimestamp - EarliestTimestamp >= CyclesPerSecond)
			{
				PacketsPerSecond = EarliestTimestamp != LatestTimestamp ? NumPackets / ((LatestTimestamp - EarliestTimestamp) / CyclesPerSecond) : 0.0f;
				EarliestTimestamp = Timestamp;
				NumPackets = -1;
			}
			LatestTimestamp = Timestamp;

			NumLostPackets += SerialNumber > LatestSerialNumber ? SerialNumber - LatestSerialNumber - 1 : 0;
			LatestSerialNumber = SerialNumber;

			++NumPackets;
		}

		void InvalidPacket()
		{
			++NumInvalidPackets;
		}

		void LostPackets()
		{
			++NumLostPackets;
		}

		float GetPacketsPerSecond() const
		{
			const uint32 Timestamp = FPlatformTime::Cycles();
			return Timestamp - LatestTimestamp <= CyclesPerSecond ? PacketsPerSecond : 0.0f;
		}

		uint32 GetInvalidPackets() const
		{
			return NumInvalidPackets;
		}

		uint32 GetLostPackets() const
		{
			return NumLostPackets;
		}

	private:
		uint32 EarliestTimestamp = 0;
		uint32 LatestTimestamp = 0;
		uint32 LatestSerialNumber = -1;
		uint32 NumPackets = 0;
		uint32 NumInvalidPackets = 0;
		uint32 NumLostPackets = 0;
		float PacketsPerSecond = 0.0f;
		const double CyclesPerSecond = 1.0 / FPlatformTime::GetSecondsPerCycle();
	};
}

#endif
