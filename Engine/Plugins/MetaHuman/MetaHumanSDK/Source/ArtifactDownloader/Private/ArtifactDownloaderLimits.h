// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

namespace UE::ArtifactDownloader
{
/** Retry and resume numbers. Constants in code, not settings. */
struct FArtifactLimits
{
	/** Seconds with no bytes in or out before a download attempt fails. */
	float ActivityTimeoutSeconds = 30.f;

	/** Retries of a service call on 429, 500, 502, 503 or 504. Never when it cannot connect. */
	int32 ServiceCallRetries = 3;

	/** Seconds a service call may take, retries included. */
	float ServiceCallTimeoutSeconds = 300.f;

	/** Download attempts in a row with no new furthest byte before giving up. */
	int32 AttemptsWithoutProgress = 8;

	/** Seconds with no new furthest byte before giving up. */
	float SecondsWithoutProgress = 600.f;

	/** First wait between download attempts. Doubles after each one. */
	float BackoffFirstSeconds = 2.f;

	/** Longest wait between download attempts. */
	float BackoffMaxSeconds = 30.f;
};

/** Bytes hashed between two looks at the cancel flag. */
inline constexpr int64 VerifyChunkBytes = 1024 * 1024;

namespace LimitsPrivate
{
inline FArtifactLimits& Current()
{
	static FArtifactLimits Limits;
	return Limits;
}
} // namespace LimitsPrivate

/** The numbers in use. */
inline const FArtifactLimits& GetLimits()
{
	return LimitsPrivate::Current();
}

#if WITH_DEV_AUTOMATION_TESTS
/** Swaps the limits for one test. Real Gets in this editor use them too. */
class FScopedArtifactLimits
{
public:
	explicit FScopedArtifactLimits(const FArtifactLimits& Limits)
	    : Saved(LimitsPrivate::Current())
	{
		LimitsPrivate::Current() = Limits;
	}

	~FScopedArtifactLimits()
	{
		LimitsPrivate::Current() = Saved;
	}

	FScopedArtifactLimits(const FScopedArtifactLimits&) = delete;
	FScopedArtifactLimits& operator=(const FScopedArtifactLimits&) = delete;

private:
	FArtifactLimits Saved;
};
#endif
} // namespace UE::ArtifactDownloader
