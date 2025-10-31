// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Experimental/BuildServerInterface.h"

namespace UE::Zen::Build
{
	struct FBuildState
	{
		FString Namespace;
		TArray<UE::Zen::Build::FBuildServiceInstance::FBuildRecord> Results;
	};

	struct FListBuildsState
	{
		std::atomic<uint32> PendingQueries;
		TArray<FBuildState> QueryState;
	};
} // namespace UE::Zen::Build

