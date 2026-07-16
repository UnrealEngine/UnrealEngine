// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#if WITH_MODULAR_TEST_RUNNER

class FConfigFile;

namespace UE::MTF
{
	// One line per key in a reported section of a user-layer config file. A section is reported when its name is in
	// WatchedSections or ends in "DeveloperSettings" (per-user UDeveloperSettings classes routinely alter PIE behavior).
	MODULARTESTRUNNER_API TArray<FString> BuildConfigFingerprintLines(const FConfigFile& UserConfig, TConstArrayView<FString> WatchedSections);

	// Logs machine-local overrides that can skew a run: user-layer editor and engine config plus ConsoleVariables.ini
	// startup cvars, closing with an order-independent digest so two runs' environments compare at a glance.
	MODULARTESTRUNNER_API void LogEnvironmentFingerprint();
}

#endif // WITH_MODULAR_TEST_RUNNER
