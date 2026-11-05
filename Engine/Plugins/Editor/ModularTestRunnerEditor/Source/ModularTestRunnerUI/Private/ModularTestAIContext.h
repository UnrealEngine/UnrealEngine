// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#if WITH_MODULAR_TEST_RUNNER

class FPluginItem;
class FSuiteItem;

namespace ModularTestAIContext
{
	// Exported: ModularTestRunnerUITests's automation tests call these directly, bypassing the module boundary.
	MODULARTESTRUNNERUI_API FString BuildContextForNewSuite(const FPluginItem& Plugin);
	MODULARTESTRUNNERUI_API FString BuildContextForNewTest(const FSuiteItem& Suite);
}

#endif // WITH_MODULAR_TEST_RUNNER
