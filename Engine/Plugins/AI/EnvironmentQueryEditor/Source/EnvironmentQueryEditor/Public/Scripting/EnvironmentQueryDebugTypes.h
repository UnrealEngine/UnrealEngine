// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "EnvironmentQuery/EnvQueryTypes.h"
#include "Math/Vector.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"

#include "EnvironmentQueryDebugTypes.generated.h"

/** One item of a recorded testing pawn step, as the pawn's viewport draws it. */
USTRUCT(meta = (PythonType))
struct FEnvQueryPreviewItem
{
	GENERATED_BODY()

	/** Stable across the steps of one run; the "[n]" of the label in the run modes that return several items. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 RawId = INDEX_NONE;

	UPROPERTY(meta = (PythonReadOnly))
	FVector Location = FVector::ZeroVector;

	/** False for a discarded item; the viewport draws those only with Draw Failed Items on. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bPassed = false;

	/** The item's raw score, the number its label prints; 0 while no test has run and for a discarded item. */
	UPROPERTY(meta = (PythonReadOnly))
	float Score = 0.f;

	/** The viewport label: "[id] score", "Winner score", "score" or "Test(index)"; empty while no test has run, and for a discarded item no test failed. */
	UPROPERTY(meta = (PythonReadOnly))
	FString Label;

	/** Index into the step's PerformedTestNames of the test that discarded the item; INDEX_NONE for a passed item or one discarded without a failing test. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 FailedTestIndex = INDEX_NONE;

	/** Name of the test that discarded the item; empty when FailedTestIndex is INDEX_NONE. */
	UPROPERTY(meta = (PythonReadOnly))
	FString FailedTestName;

	/** The score the EQS debugger shows for the failure, which the engine sets to -1; 0 when FailedTestIndex is INDEX_NONE. */
	UPROPERTY(meta = (PythonReadOnly))
	float FailedTestValue = 0.f;

	/** The reason text the failing test gave, often empty. */
	UPROPERTY(meta = (PythonReadOnly))
	FString FailedDescription;
};

/** One step recorded by a testing pawn's preview run. */
USTRUCT(meta = (PythonType))
struct FEnvQueryPreviewStep
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadOnly))
	int32 StepIndex = INDEX_NONE;

	/** Index of the query option the step ran. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 OptionIndex = INDEX_NONE;

	/** Tests run so far, in the order they ran, which need not be the order of the query's graph. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FString> PerformedTestNames;

	/** Processing until the run's last step. */
	UPROPERTY(meta = (PythonReadOnly))
	TEnumAsByte<EEnvQueryStatus::Type> Status = EEnvQueryStatus::Processing;

	/** The step holds more than the 10000 entries per list the viewport walks, so Items may be incomplete. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bTruncated = false;

	/** Passed items first, then discarded ones. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FEnvQueryPreviewItem> Items;
};

/** One row of the EQS editor's Profiler tab. Times are in milliseconds. */
USTRUCT(meta = (PythonType))
struct FEnvQueryProfilerEntry
{
	GENERATED_BODY()

	/** The row name: the EQS manager's name for its copy of the query asset, the asset's name numbered and with a run mode suffix (EQ_Foo_0_AllMatching). */
	UPROPERTY(meta = (PythonReadOnly))
	FName QueryName;

	/** "Max (ms)" */
	UPROPERTY(meta = (PythonReadOnly))
	float WorstTimeMs = 0.f;

	/** "Avg (ms)" */
	UPROPERTY(meta = (PythonReadOnly))
	float AverageTimeMs = 0.f;

	/** "Load": the share of the EQS tick budget, 0..1. */
	UPROPERTY(meta = (PythonReadOnly))
	float AverageLoad = 0.f;

	/** "Count" */
	UPROPERTY(meta = (PythonReadOnly))
	int32 NumRuns = 0;
};

/** The overlay of one generator or test in "Show details for current query". Times are in milliseconds. */
USTRUCT(meta = (PythonType))
struct FEnvQueryProfilerStep
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadOnly))
	bool bIsGenerator = false;

	/** A generator's position among its option's generators (0 unless the option runs a Composite), or a test's index among its option's tests in the asset. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 Index = INDEX_NONE;

	/** Recorded only for the generators of a Composite; NAME_None otherwise. */
	UPROPERTY(meta = (PythonReadOnly))
	FName GeneratorName;

	/** "Average run" */
	UPROPERTY(meta = (PythonReadOnly))
	float AverageTimeMs = 0.f;

	/** "Worst run": time and item count of the step in the most expensive run. */
	UPROPERTY(meta = (PythonReadOnly))
	float WorstTimeMs = 0.f;

	UPROPERTY(meta = (PythonReadOnly))
	int32 WorstNumItems = 0;
};

/** The overlay of one option in "Show details for current query". */
USTRUCT(meta = (PythonType))
struct FEnvQueryProfilerOption
{
	GENERATED_BODY()

	/** Index among the query asset's options. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 OptionIndex = INDEX_NONE;

	/** "Pick rate", 0..1. */
	UPROPERTY(meta = (PythonReadOnly))
	float PickRate = 0.f;

	/** Generators first, then tests. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FEnvQueryProfilerStep> Steps;
};

/** A Profiler row with what "Show details for current query" and the tick load graph show for it. */
USTRUCT(meta = (PythonType))
struct FEnvQueryProfilerDetails
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadOnly))
	FEnvQueryProfilerEntry Summary;

	/** Empty when the recorded runs stored no per-step data. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FEnvQueryProfilerOption> Options;

	/** The tick load graph: the share of the EQS tick budget per recorded frame, 0..1, oldest first; empty when none was recorded. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<float> TickLoad;
};
