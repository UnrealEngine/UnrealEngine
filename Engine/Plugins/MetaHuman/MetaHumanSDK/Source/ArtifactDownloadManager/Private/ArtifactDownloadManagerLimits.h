// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Object.h"

#include "ArtifactDownloadManagerLimits.generated.h"

/** Retry and resume numbers, read from the MetaHumanSDK ini. Not shown in the settings UI. */
UCLASS(Config = MetaHumanSDK)
class UArtifactDownloadManagerLimits : public UObject
{
	GENERATED_BODY()

public:
	/** Defaults when the ini has no value. The ini repeats them. */
	static constexpr float DefaultActivityTimeoutSeconds = 30.f;
	static constexpr float DefaultServiceCallTimeoutSeconds = 300.f;
	static constexpr int32 DefaultServiceCallRetries = 3;
	static constexpr int32 DefaultAttemptsWithoutProgress = 8;
	static constexpr float DefaultSecondsWithoutProgress = 600.f;
	static constexpr float DefaultBackoffFirstSeconds = 2.f;
	static constexpr float DefaultBackoffMaxSeconds = 30.f;

	/** Seconds with no bytes in or out before an attempt fails. */
	UPROPERTY(Config)
	float ActivityTimeoutSeconds = DefaultActivityTimeoutSeconds;

	/** Seconds a service call may take in total. */
	UPROPERTY(Config)
	float ServiceCallTimeoutSeconds = DefaultServiceCallTimeoutSeconds;

	/** Retries of a service call on 429, 500, 502, 503 or 504. */
	UPROPERTY(Config)
	int32 ServiceCallRetries = DefaultServiceCallRetries;

	/** Stream attempts in a row with no new furthest byte before giving up. */
	UPROPERTY(Config)
	int32 AttemptsWithoutProgress = DefaultAttemptsWithoutProgress;

	/** Seconds with no new furthest byte before giving up. */
	UPROPERTY(Config)
	float SecondsWithoutProgress = DefaultSecondsWithoutProgress;

	/** First wait between attempts. Doubles after each failed attempt. */
	UPROPERTY(Config)
	float BackoffFirstSeconds = DefaultBackoffFirstSeconds;

	/** Longest wait between attempts. */
	UPROPERTY(Config)
	float BackoffMaxSeconds = DefaultBackoffMaxSeconds;
};
