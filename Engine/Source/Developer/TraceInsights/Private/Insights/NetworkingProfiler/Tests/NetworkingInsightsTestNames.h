// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
