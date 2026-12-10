// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "NavDrivablePathTypes.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"
#include "UObject/SoftObjectPath.h"
#include "NavDrivablePathTestSettings.generated.h"

/** One map the benchmark test runs on: the pairs it draws, the seed they come from and the plan parameters they plan with. */
USTRUCT()
struct FNavDrivablePathBenchmarkMap
{
	GENERATED_BODY()

	UPROPERTY()
	FSoftObjectPath Map;

	/** Start and goal pairs drawn on the navmesh; every parameter variant plans the same pairs. */
	UPROPERTY()
	int32 NumPairs = 64;

	UPROPERTY()
	int32 Seed = 2026;

	/** Feeds the "as configured" variant; the other variants switch the band and the sparse lattice off from here. */
	UPROPERTY()
	FNavDrivablePathPlanParams Params;
};

/**
 * Maps the authored-map tests run on, read from the project's DefaultEditor.ini under
 * [/Script/NavDrivablePathTestSuite.NavDrivablePathTestSettings]. Empty lists add no test entries, so the plugin names no content.
 */
UCLASS(Config = Editor, DefaultConfig)
class UNavDrivablePathTestSettings : public UObject
{
	GENERATED_BODY()

public:
	/** Maps whose testing-actor pairs the scenario test checks against their ExpectedPlanStage. */
	UPROPERTY(Config)
	TArray<FSoftObjectPath> ScenarioMaps;

	UPROPERTY(Config)
	TArray<FNavDrivablePathBenchmarkMap> BenchmarkMaps;

	/** Maps whose testing-actor pairs the scenario benchmark plans and times; every pair must plan, at whatever stage. */
	UPROPERTY(Config)
	TArray<FSoftObjectPath> ScenarioBenchmarkMaps;

	/** Sets how many times the benchmark plans each pair on ScenarioBenchmarkMaps; it keeps the median and the smallest planner time. */
	UPROPERTY(Config)
	int32 NumScenarioBenchmarkRepetitions = 5;
};
