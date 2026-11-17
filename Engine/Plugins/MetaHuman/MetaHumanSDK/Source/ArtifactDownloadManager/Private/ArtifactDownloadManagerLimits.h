// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Object.h"

#include "ArtifactDownloadManagerLimits.generated.h"

/** Retry and resume numbers. Set only in the MetaHumanSDK ini. Not shown in the settings UI. */
UCLASS(Config = MetaHumanSDK)
class UArtifactDownloadManagerLimits : public UObject
{
	GENERATED_BODY()

public:
	/** Allowed range of each ini number. A value outside it is clamped. */
	static constexpr float MinActivityTimeoutSeconds = 5.f;
	static constexpr float MaxActivityTimeoutSeconds = 600.f;
	static constexpr float MinServiceCallTimeoutSeconds = 60.f;
	static constexpr float MaxServiceCallTimeoutSeconds = 3600.f;
	static constexpr int32 MinServiceCallRetries = 0;
	static constexpr int32 MaxServiceCallRetries = 10;
	static constexpr int32 MinAttemptsWithoutProgress = 1;
	static constexpr int32 MaxAttemptsWithoutProgress = 100;
	static constexpr float MinSecondsWithoutProgress = 60.f;
	static constexpr float MaxSecondsWithoutProgress = 86400.f;
	static constexpr float MinBackoffFirstSeconds = 0.1f;
	static constexpr float MaxBackoffFirstSeconds = 60.f;
	static constexpr float MinBackoffMaxSeconds = 1.f;
	static constexpr float MaxBackoffMaxSeconds = 600.f;

	/** The ini numbers, clamped to their ranges. */
	float GetActivityTimeoutSeconds() const
	{
		return ClampFloat(ActivityTimeoutSeconds, MinActivityTimeoutSeconds, MaxActivityTimeoutSeconds);
	}

	float GetServiceCallTimeoutSeconds() const
	{
		return ClampFloat(ServiceCallTimeoutSeconds, MinServiceCallTimeoutSeconds, MaxServiceCallTimeoutSeconds);
	}

	int32 GetServiceCallRetries() const
	{
		return FMath::Clamp(ServiceCallRetries, MinServiceCallRetries, MaxServiceCallRetries);
	}

	int32 GetAttemptsWithoutProgress() const
	{
		return FMath::Clamp(AttemptsWithoutProgress, MinAttemptsWithoutProgress, MaxAttemptsWithoutProgress);
	}

	float GetSecondsWithoutProgress() const
	{
		return ClampFloat(SecondsWithoutProgress, MinSecondsWithoutProgress, MaxSecondsWithoutProgress);
	}

	float GetBackoffFirstSeconds() const
	{
		return ClampFloat(BackoffFirstSeconds, MinBackoffFirstSeconds, MaxBackoffFirstSeconds);
	}

	float GetBackoffMaxSeconds() const
	{
		return ClampFloat(BackoffMaxSeconds, MinBackoffMaxSeconds, MaxBackoffMaxSeconds);
	}

private:
#if WITH_DEV_AUTOMATION_TESTS
	/** Tests set out-of-range values. */
	friend struct FArtifactDownloadManagerLimitsTestAccess;
#endif

	/** Seconds with no bytes in or out before an attempt fails. */
	UPROPERTY(Config)
	float ActivityTimeoutSeconds = 0.f;

	/** Seconds a service call may take in total. */
	UPROPERTY(Config)
	float ServiceCallTimeoutSeconds = 0.f;

	/** Retries of a service call on 429, 500, 502, 503 or 504. */
	UPROPERTY(Config)
	int32 ServiceCallRetries = 0;

	/** Stream attempts in a row with no new furthest byte before giving up. */
	UPROPERTY(Config)
	int32 AttemptsWithoutProgress = 0;

	/** Seconds with no new furthest byte before giving up. */
	UPROPERTY(Config)
	float SecondsWithoutProgress = 0.f;

	/** First wait between attempts. Doubles after each failed attempt. */
	UPROPERTY(Config)
	float BackoffFirstSeconds = 0.f;

	/** Longest wait between attempts. */
	UPROPERTY(Config)
	float BackoffMaxSeconds = 0.f;

	/** A value that is not a number becomes Min. */
	static float ClampFloat(const float Value, const float Min, const float Max)
	{
		return FMath::IsNaN(Value) ? Min : FMath::Clamp(Value, Min, Max);
	}
};
