// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Insights/Tests/InsightsTestUtils.h"

namespace UE::Insights::Automation::TestNames
{
	inline FString GetNetworkingInsightsUnitTestName()
	{
		return FString(UnitTests) + TEXT("NetworkingInsights.");
	}

	inline FString GetNetworkingInsightsTraceTestName()
	{
		return FString(ViewerStaticTraceTests) + TEXT("NetworkingInsights.");
	}
} // namespace UE::Insights::Automation::TestNames
