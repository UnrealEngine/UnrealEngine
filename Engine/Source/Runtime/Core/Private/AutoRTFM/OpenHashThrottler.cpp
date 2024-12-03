// Copyright Epic Games, Inc. All Rights Reserved.

#if (defined(__AUTORTFM) && __AUTORTFM)

#include "OpenHashThrottler.h"
#include "AutoRTFM/Utils.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AssertionMacros.h"
#include "HAL/PlatformTime.h"
#include "WriteLog.h"

namespace AutoRTFM
{

FOpenHashThrottler::FHashScope::FHashScope(FOpenHashThrottler& Throttler, const void* OpenReturnAddress, const FWriteLog& WriteLog)
	: Throttler(Throttler)
	, WriteLog(WriteLog)
	, OpenReturnAddress(OpenReturnAddress)
	, StartTime(FPlatformTime::Seconds())
{
}

FOpenHashThrottler::FOpenHashThrottler(FSeconds LogInterval, FSeconds AdjustThrottleInterval, FSeconds TargetFractionHashing)
	: LogInterval(LogInterval)
	, AdjustThrottleInterval(AdjustThrottleInterval)
	, TargetFractionHashing(TargetFractionHashing)
{
}

FOpenHashThrottler::FHashScope::~FHashScope()
{
	const FSeconds EndTime = FPlatformTime::Seconds();
	Throttler.Update(StartTime, EndTime, OpenReturnAddress, WriteLog);
}

void FOpenHashThrottler::Update(FSeconds StartTime, FSeconds EndTime, const void* OpenReturnAddress, const FWriteLog& WriteLog)
{
	UpdateThrottlingData(StartTime, EndTime, OpenReturnAddress);
	UpdateLogStats(StartTime, EndTime, OpenReturnAddress, WriteLog);
}

double FOpenHashThrottler::HashProbabilityFor(const void* OpenReturnAddress)
{
	if (FOpenAddressInfo* Info = ThrottlingData.Opens.Find(OpenReturnAddress))
	{
		return Info->Probability;
	}

	// No data for this open return address - default to 1.
	return 1.0;
}

bool FOpenHashThrottler::ShouldHashFor(const void* OpenReturnAddress)
{
	return FMath::FRand() < HashProbabilityFor(OpenReturnAddress);
}

void FOpenHashThrottler::UpdateThrottlingData(FSeconds StartTime, FSeconds EndTime, const void* OpenReturnAddress)
{
	const FSeconds HashDuration = EndTime - StartTime;
	ThrottlingData.Opens.FindOrAdd(OpenReturnAddress).TimeSpentHashing += HashDuration;
	ThrottlingData.TotalTimeSpentHashing += HashDuration;
	if (ThrottlingData.TotalTimeSpentHashing < AdjustThrottleInterval)
	{
		return;
	}

	// Count the number of opens that performed hashing this update.
	size_t NumOpensThatHashed = 0;
	for (auto& It : ThrottlingData.Opens)
	{
		if (It.Value.TimeSpentHashing > 0)
		{
			NumOpensThatHashed++;
		}
	}
	ensure(NumOpensThatHashed > 0); // Otherwise how is ThrottlingData.TotalTimeSpentHashing non zero?

	// Time in seconds since the last update of the throttling data.
	const FSeconds TimeSinceLastUpdate = EndTime - ThrottlingData.Timestamp;
	// Fraction of the time since the last update spent hashing.
	const double TotalFractionHashing = ThrottlingData.TotalTimeSpentHashing / TimeSinceLastUpdate;
	// Probability multiplier to reach the target time spent hashing.
	const double TotalGain = TargetFractionHashing / TotalFractionHashing;

	// Calculate the average amount of time spent hashing for all opens this update.
	const double AverageOpenTimeHashing = ThrottlingData.TotalTimeSpentHashing / static_cast<double>(NumOpensThatHashed);

	// Apply the probability multiplier and normalize the time spent in each open.
	for (auto& It : ThrottlingData.Opens)
	{
		if (It.Value.TimeSpentHashing > 0)
		{
			// Calculate the target probability to normalize the time spent in each open, and
			// to aim for the target total fractional time spent in hashing (TargetFractionHashing).
			const double TargetProbability = FMath::Clamp(TotalGain * AverageOpenTimeHashing / It.Value.TimeSpentHashing, 0, 1);
			// Interpolate towards the target probability at 50% per second.
			const double InterpolationFactor = FMath::Pow(0.5, TimeSinceLastUpdate);
			It.Value.Probability = FMath::Lerp(TargetProbability, It.Value.Probability, InterpolationFactor);
			// Reset the TimeSpentHashing for this open.
			It.Value.TimeSpentHashing = 0;
		}
	}

	ThrottlingData.TotalTimeSpentHashing = 0;
	ThrottlingData.Timestamp = EndTime;
}

void FOpenHashThrottler::UpdateLogStats(FSeconds StartTime, FSeconds EndTime, const void* OpenReturnAddress, const FWriteLog& WriteLog)
{
	const FSeconds HashDuration = EndTime - StartTime;
	LogStats.TimeSpentHashing += HashDuration;
	LogStats.NumHashCalls++;
	LogStats.NumBytesHashed += WriteLog.TotalSize();
	LogStats.NumWriteRecords += WriteLog.Num();
	if (LogStats.TimeSpentHashing < LogInterval)
	{
		return;
	}

	const double TimeSinceLastLog = EndTime - LogStats.Timestamp;
	UE_LOG(LogAutoRTFM, Display,
		TEXT("Transaction Hash Statistics\n")
		TEXT("-----------------------------\n")
		/* a */ TEXT("%f / %f seconds spent hashing (%.3f%%)\n")
		/* b */ TEXT(" * %zu hash calls (avr: %.3f calls/second)\n")
		/* c */ TEXT(" * %zu bytes hashed (avr: %.3f bytes/call, %.3f bytes/second)\n")
		/* d */ TEXT(" * %zu write records (avr: %.3f records/call)\n"),
		/* a.0 */ LogStats.TimeSpentHashing,
		/* a.1 */ TimeSinceLastLog,
		/* a.2 */ 100 * LogStats.TimeSpentHashing / TimeSinceLastLog,
		/* b.0 */ LogStats.NumHashCalls,
		/* b.1 */ static_cast<double>(LogStats.NumHashCalls) / TimeSinceLastLog,
		/* c.0 */ LogStats.NumBytesHashed,
		/* c.1 */ static_cast<double>(LogStats.NumBytesHashed) / static_cast<double>(LogStats.NumHashCalls),
		/* c.2 */ static_cast<double>(LogStats.NumBytesHashed) / LogStats.TimeSpentHashing,
		/* d.0 */ LogStats.NumWriteRecords,
		/* d.1 */ static_cast<double>(LogStats.NumWriteRecords) / static_cast<double>(LogStats.NumHashCalls));
	
	LogStats = FLogStats{};
	LogStats.Timestamp = EndTime;
}

} // namespace AutoRTFM

#endif // defined(__AUTORTFM) && __AUTORTFM
