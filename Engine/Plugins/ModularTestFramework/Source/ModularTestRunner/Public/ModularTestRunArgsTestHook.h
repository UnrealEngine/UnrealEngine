// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Misc/Optional.h"

#if WITH_MODULAR_TEST_RUNNER && !UE_BUILD_SHIPPING

namespace UE::MTF
{
	// What a ModularTest.Run / Mount console command takes from its args.
	struct FParsedRunArgsForTest
	{
		FString TestNameFilter;
		TArray<FString> PluginNames;
		bool bTestDependencies = false;
		bool bListTestOrder = false;
		int32 RunCount = 1;

		// The -flags the run's tests read through GetRunArgs; unset unless -ModularTest.KeepRunArgs is among the args
		TOptional<FString> KeptArgs;
	};

	// Test seam: parses the args as the console commands do. Logs the same warnings for unknown flags.
	MODULARTESTRUNNER_API FParsedRunArgsForTest ParseRunArgsForTest(const TArray<FString>& Args);
}

#endif
