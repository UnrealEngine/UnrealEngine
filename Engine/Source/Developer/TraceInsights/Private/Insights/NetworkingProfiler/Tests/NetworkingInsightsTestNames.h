// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Insights/Tests/InsightsTestUtils.h"

namespace UE::Insights::Automation::TestNames
{
	inline FString GetNetworkingInsightsUnitTestName()
	{
		return FString(UnitTests) + TEXT("NetworkingInsights.");
	}

	// Tests that check whichever network trace the user has open. Kept out of the UnrealInsights.Trace and
	// UnrealInsights.Analysis prefixes selected by the Insights viewer automation, which opens its own fixed trace.
	inline FString GetNetworkingInsightsManualTestName()
	{
		return TEXT("UnrealInsights.Manual.NetworkingInsights.");
	}
} // namespace UE::Insights::Automation::TestNames
