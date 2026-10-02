// Copyright Epic Games, Inc. All Rights Reserved.

#include "NDITimecode.h"

#include "Misc/FrameRate.h"
#include "Misc/Timecode.h"
#include "Misc/Timespan.h"

namespace UE::NDIMedia
{
	int64 ToNDITimecode(const FTimecode& InTimecode, const FFrameRate& InFrameRate)
	{
		// Handling drop frame logic is too troublesome. Using engine types to do it.
		if (InTimecode.bDropFrameFormat)
		{
			// Remark: Potential overflow conditions.
			// 1- converts to frames stored as int32. Overflow frequency at 60 fps: ~414 days.
			// 2- converts frames to seconds as double, which can only keep nano-second precision for a week. (source: https://randomascii.wordpress.com/2012/02/13/dont-store-that-in-a-float/)
			const FTimespan TimeSpan = InTimecode.ToTimespan(InFrameRate);

			// Ticks are defined as 100 ns so it matches with NDI's timecode tick.
			static_assert(ETimespan::NanosecondsPerTick == 100);
			return TimeSpan.GetTicks();
		}
		else
		{
			// Our own implementation.
			// Doesn't depend on engine types to avoid issues with change of ticks definitions.
			static const int64 NanosecondsPerTick = 100;		// NDI tick is 100 ns.
			static const int64 TicksPerSecond = 1000000000 / NanosecondsPerTick;
			static const int64 TicksPerMinute = TicksPerSecond * 60;
			static const int64 TicksPerHour = TicksPerMinute * 60;

			const double FramesPerSecond = InFrameRate.AsDecimal();
			const int64 TicksPerFrame = static_cast<int64>(static_cast<double>(TicksPerSecond) / FramesPerSecond);

			return InTimecode.Frames * TicksPerFrame
				+ InTimecode.Seconds * TicksPerSecond
				+ InTimecode.Minutes * TicksPerMinute
				+ InTimecode.Hours * TicksPerHour;
		}
	}
}
