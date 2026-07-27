// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ModularTestLiveEvents.h"

struct FModularTestLiveStatus
{
	bool bRunning = false;
	int32 CompletedTests = 0;
	int32 TotalTests = 0;
	FString CurrentTestPath;
	FString PhaseDisplayName;
	FString SuiteDisplayName;
	double PhaseStartSeconds = 0.0;
	double PhaseBudgetSeconds = 0.0;
	FString DetailText;
	double RunStartSeconds = 0.0;
};

#if WITH_MODULAR_TEST_RUNNER

namespace UE::MTF
{
	MODULARTESTRUNNER_API EModularTestPhaseOutcome MapSuiteSetupOutcome(bool bGateSkipped, bool bTimedOut, bool bHasErrors, bool bShouldSkipTests);
}

#endif // WITH_MODULAR_TEST_RUNNER
