// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "ArtifactDownloadManagerLimits.h"

/** Raw ini values of the limits, for tests only. */
struct FArtifactDownloadManagerLimitsTestAccess
{
	static float& ActivityTimeoutSeconds(UArtifactDownloadManagerLimits& Limits)
	{
		return Limits.ActivityTimeoutSeconds;
	}

	static float& ServiceCallTimeoutSeconds(UArtifactDownloadManagerLimits& Limits)
	{
		return Limits.ServiceCallTimeoutSeconds;
	}

	static int32& ServiceCallRetries(UArtifactDownloadManagerLimits& Limits)
	{
		return Limits.ServiceCallRetries;
	}

	static int32& AttemptsWithoutProgress(UArtifactDownloadManagerLimits& Limits)
	{
		return Limits.AttemptsWithoutProgress;
	}

	static float& SecondsWithoutProgress(UArtifactDownloadManagerLimits& Limits)
	{
		return Limits.SecondsWithoutProgress;
	}

	static float& BackoffFirstSeconds(UArtifactDownloadManagerLimits& Limits)
	{
		return Limits.BackoffFirstSeconds;
	}

	static float& BackoffMaxSeconds(UArtifactDownloadManagerLimits& Limits)
	{
		return Limits.BackoffMaxSeconds;
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS
