// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Misc/DateTime.h"
#include "Misc/Timespan.h"

// Pure, unit-testable decision helpers for the mid-session OAuth refresh path. Header-only
// (inline / constexpr) so both the toolset .cpp and the automation-test .cpp can use them.
namespace UE::ToolsetRegistry::MCPClientToolsetPrivate
{
	// Refresh a cached token if it expires within this window of now (or has already expired).
	constexpr double ProactiveRefreshWindowMinutes = 5.0;

	// Clock-skew safety buffer subtracted from a refreshed token's reported lifetime.
	constexpr int32 TokenExpirySkewSeconds = 60;

	/** True when an HTTP response code is 401 Unauthorized (e.g. an expired or invalid bearer token). */
	inline bool IsUnauthorized(int32 ResponseCode)
	{
		return ResponseCode == 401;
	}

	/**
	 * True when a cached OAuth access token should be refreshed pre-emptively — it expires within
	 * RefreshWindow of Now, or has already expired. Stops a long editor session from starting on a
	 * token that dies moments later.
	 */
	inline bool ShouldProactivelyRefresh(const FDateTime& ExpiresAt, const FDateTime& Now, const FTimespan& RefreshWindow)
	{
		return (ExpiresAt - RefreshWindow) <= Now;
	}
}
