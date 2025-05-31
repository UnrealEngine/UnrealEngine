// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

#define UE_API TRACEINSIGHTSCORE_API

namespace UE::Insights
{

class FMiscUtils
{
public:
	/**
	 * Starts a new Unreal Insights instance.
	 * @param InCmdLine - The command line passed to the new UnrealInsights.exe process
	 * @returns true if UnrealInsights process is created successfully.
	 */
	static UE_API bool OpenUnrealInsights(const TCHAR* InCmdLine = nullptr);
};

} // namespace UE::Insights

#undef UE_API
