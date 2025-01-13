// Copyright Epic Games, Inc. All Rights Reserved.

#if (defined(__AUTORTFM) && __AUTORTFM)

#include "OpenHashThrottler.h"
#include "AutoRTFM/Utils.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AssertionMacros.h"
#include "HAL/PlatformTime.h"
#include "WriteLog.h"
#include <limits>

namespace AutoRTFM
{

FOpenHashThrottler::FHashScope::FHashScope(FOpenHashThrottler& Throttler, const void* OpenReturnAddress, const FWriteLog& WriteLog)
	: Throttler(Throttler)
	, WriteLog(WriteLog)
	, OpenReturnAddress(OpenReturnAddress)
	, StartTime(FPlatformTime::Seconds())
{
}

FOpenHashThrottler::FHashScope::~FHashScope()
{
	const FSeconds EndTime = FPlatformTime::Seconds();
	Throttler.OnHash(StartTime, EndTime, OpenReturnAddress, WriteLog);
}

FOpenHashThrottler::FOpenHashThrottler(FSeconds LogInterval, FSeconds AdjustThrottleInterval, FSeconds TargetFractionHashing)
	: LogInterval(LogInterval)
	, AdjustThrottleInterval(AdjustThrottleInterval)
	, TargetFractionHashing(TargetFractionHashing)
{
}

void FOpenHashThrottler::OnHash(FSeconds StartTime, FSeconds EndTime, const void* OpenReturnAddress, const FWriteLog& WriteLog)
{
	const FSeconds HashDuration = EndTime - StartTime;
	FOpenAddressInfo& OpenInfo = ThrottlingData.Opens.FindOrAdd(OpenReturnAddress);
	OpenInfo.TimeSpentHashing += HashDuration;
	OpenInfo.bActive = true;
	ThrottlingData.TotalTimeSpentHashing += HashDuration;

	LogStats.TimeSpentHashing += HashDuration;
	LogStats.NumHashCalls++;
	LogStats.NumBytesHashed += WriteLog.TotalSize();
	LogStats.NumWriteRecords += WriteLog.Num();
}

double FOpenHashThrottler::HashProbabilityFor(const void* OpenReturnAddress)
{
	if (FOpenAddressInfo* Info = ThrottlingData.Opens.Find(OpenReturnAddress))
	{
		Info->bActive = true;
		return Info->Probability;
	}

	// No data for this open return address - default to 1.
	return 1.0;
}

bool FOpenHashThrottler::ShouldHashFor(const void* OpenReturnAddress)
{
	// Multiply the results of two calls to FMath::FRand() to get decent fractional precision.
	const double RandSqr = static_cast<double>(FMath::FRand()) * static_cast<double>(FMath::FRand());
	// Negate the probability as we want to bias towards not-hashing, and if
	// either call to FRand() returns zero then RandSqr will be zero.
	const double SkipProbability = 1.0 - HashProbabilityFor(OpenReturnAddress);
	if (RandSqr > SkipProbability * SkipProbability)
	{
		LogStats.NumShouldHashForTrue++;
		return true;
	}
	LogStats.NumShouldHashForFalse++;
	return false;
}

void FOpenHashThrottler::Update(FSeconds DeltaTime /* = 0 */)
{
	const FSeconds Now = FPlatformTime::Seconds();
	if (DeltaTime == 0)
	{
		DeltaTime = (LastUpdateTimestamp > 0) ? (Now - LastUpdateTimestamp) : 0;
	}

	ThrottlingData.TimeSinceLastUpdate += DeltaTime;
	if (ThrottlingData.TimeSinceLastUpdate >= AdjustThrottleInterval)
	{
		UpdateThrottlingData();
		ThrottlingData.TimeSinceLastUpdate = 0;
	}

	LogStats.TimeSinceLastReset += DeltaTime;
	if (LogStats.TimeSinceLastReset >= LogInterval)
	{
		UpdateLogStats();
		LogStats.TimeSinceLastReset = 0;
	}

	LastUpdateTimestamp = Now;
}

void FOpenHashThrottler::UpdateThrottlingData()
{
	// Count the number of opens that were active and those that performed hashing this update.
	size_t NumActiveOpens = 0;
	size_t NumOpensThatHashed = 0;
	for (auto& It : ThrottlingData.Opens)
	{
		if (It.Value.bActive)
		{
			NumActiveOpens++;
		}
		if (It.Value.TimeSpentHashing > 0)
		{
			NumOpensThatHashed++;
		}
	}

	// Active is a superset of those that hashed.
	ensure(NumActiveOpens >= NumOpensThatHashed);

	if (NumActiveOpens == 0)
	{
		return; // No opens were queried or used this update.
	}

	// Probability multiplier to reach the target time spent hashing.
	const double TotalGain = TargetFractionHashing * ThrottlingData.TimeSinceLastUpdate / ThrottlingData.TotalTimeSpentHashing;

	// Average time spent hashing per open
	const double AverageTimeSpentHashingPerOpen =
		ThrottlingData.TotalTimeSpentHashing / static_cast<double>(FMath::Max<size_t>(NumOpensThatHashed, 1));

	// Apply the probability multiplier and normalize the time spent in each open.
	for (auto& It : ThrottlingData.Opens)
	{
		if (!It.Value.bActive)
		{
			continue;
		}

		// Calculate the target probability to normalize the time spent in each open, and
		// to aim for the target total fractional time spent in hashing (TargetFractionHashing).

		// Something non-zero, so we can scale probabilities back up with multiplications.
		const double MinProbability = 1e-6;

		// The time spent hashing this open this update
		const FSeconds TimeSpentHashing = It.Value.TimeSpentHashing;
		
		// Target probability starts with the current probability
		double TargetProbability = FMath::Max(It.Value.Probability, MinProbability);

		// Adjust for the relative time spent hashing this open compared to the others.
		if (TimeSpentHashing > 0)
		{
			TargetProbability *= AverageTimeSpentHashingPerOpen / TimeSpentHashing;
		}

		// If the open was hashed this update, or probabilities are being raised
		// then adjust by the total gain for all opens.
		if (TimeSpentHashing > 0 || TotalGain > 1)
		{
			TargetProbability *= TotalGain;
		}

		// Finally clamp between 0..1
		TargetProbability = FMath::Clamp(TargetProbability, 0, 1);
		
		if (TargetProbability < It.Value.Probability)
		{
			// Probability is being reduced.
			// Apply target probability immediately to ensure the application doesn't stall.
			It.Value.Probability = TargetProbability;
		}
		else
		{
			// Probability is being increased.
			// Interpolate to the new target probability at 15% per second.
			It.Value.Probability = FMath::Lerp(TargetProbability, It.Value.Probability, FMath::Pow(0.85, ThrottlingData.TimeSinceLastUpdate));
		}

		// Reset the TimeSpentHashing and bActive state for this open.
		It.Value.TimeSpentHashing = 0;
		It.Value.bActive = false;
	}

	ThrottlingData.TotalTimeSpentHashing = 0;
}

void FOpenHashThrottler::UpdateLogStats()
{
	if (!AutoRTFM::ForTheRuntime::GetMemoryValidationStatisticsEnabled())
	{
		return;
	}

	const double TimeSinceLastLog = LogStats.TimeSinceLastReset;
	UE_LOG(LogAutoRTFM, Display,
		TEXT("Transaction Hash Statistics\n")
		TEXT("-----------------------------\n")
		/* a */ TEXT("%f / %f seconds spent hashing (%.1f%%, target: %.1f%%)\n")
		/* b */ TEXT(" * %zu hash calls (avr: %.1f calls/second)\n")
		/* c */ TEXT(" * %zu / %zu open validations skipped (%.1f%%)\n")
		/* d */ TEXT(" * %zu bytes hashed (avr: %.1f bytes/call, %.1f bytes/second)\n")
		/* e */ TEXT(" * %zu write records (avr: %.1f records/call)\n"),
		/* a.0 */ LogStats.TimeSpentHashing,
		/* a.1 */ TimeSinceLastLog,
		/* a.2 */ 100 * LogStats.TimeSpentHashing / TimeSinceLastLog,
		/* a.3 */ 100 * TargetFractionHashing,
		/* b.0 */ LogStats.NumHashCalls,
		/* b.1 */ static_cast<double>(LogStats.NumHashCalls) / TimeSinceLastLog,
		/* c.0 */ LogStats.NumShouldHashForFalse,
		/* c.1 */ LogStats.NumShouldHashForTrue + LogStats.NumShouldHashForFalse,
		/* c.2 */ 100 * static_cast<double>(LogStats.NumShouldHashForFalse) / static_cast<double>(LogStats.NumShouldHashForTrue + LogStats.NumShouldHashForFalse),
		/* d.0 */ LogStats.NumBytesHashed,
		/* d.1 */ static_cast<double>(LogStats.NumBytesHashed) / static_cast<double>(LogStats.NumHashCalls),
		/* d.2 */ static_cast<double>(LogStats.NumBytesHashed) / LogStats.TimeSpentHashing,
		/* e.0 */ LogStats.NumWriteRecords,
		/* e.1 */ static_cast<double>(LogStats.NumWriteRecords) / static_cast<double>(LogStats.NumHashCalls));
		
	LogStats = FLogStats{};
}

} // namespace AutoRTFM

#endif // defined(__AUTORTFM) && __AUTORTFM
