// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AutomationState.h"
#include "AsyncFunctionResult/AsyncFunctionResultBool.h"
#include "ToolsetRegistry/ToolsetDefinition.h"

#include "AutomationTestToolset.generated.h"

/** A single automation test's outcome within an FAutomationTestRunResults. */
USTRUCT(BlueprintType)
struct FAutomationTestResultEntry
{
	GENERATED_BODY()

	/** Full test path, as returned by ListTests. */
	UPROPERTY(BlueprintReadOnly, Category = "AutomationTestToolset")
	FString Name;

	/** The test's outcome. */
	UPROPERTY(BlueprintReadOnly, Category = "AutomationTestToolset")
	EAutomationState State = EAutomationState::NotRun;

	/** Test execution duration in seconds. */
	UPROPERTY(BlueprintReadOnly, Category = "AutomationTestToolset")
	float Duration = 0.0f;

	/** Error messages logged during the test. */
	UPROPERTY(BlueprintReadOnly, Category = "AutomationTestToolset")
	TArray<FString> Errors;

	/** Warning messages logged during the test. */
	UPROPERTY(BlueprintReadOnly, Category = "AutomationTestToolset")
	TArray<FString> Warnings;
};

/** Summary of a test run. Returned by GetTestResults, and as the completion value of
 * RunTests / RunTestsByFilter. */
USTRUCT(BlueprintType)
struct FAutomationTestRunResults
{
	GENERATED_BODY()

	/** Per-test outcomes for the tests that were run. */
	UPROPERTY(BlueprintReadOnly, Category = "AutomationTestToolset")
	TArray<FAutomationTestResultEntry> Tests;

	UPROPERTY(BlueprintReadOnly, Category = "AutomationTestToolset")
	int32 Passed = 0;

	UPROPERTY(BlueprintReadOnly, Category = "AutomationTestToolset")
	int32 Failed = 0;

	UPROPERTY(BlueprintReadOnly, Category = "AutomationTestToolset")
	int32 Skipped = 0;

	UPROPERTY(BlueprintReadOnly, Category = "AutomationTestToolset")
	int32 Total = 0;

	UPROPERTY(BlueprintReadOnly, Category = "AutomationTestToolset")
	float Duration = 0.0f;
};

/** Async tool call result that completes with a test run summary. */
UCLASS(BlueprintType)
class UToolCallAsyncResultAutomationTestRun : public UAsyncFunctionResult
{
	GENERATED_BODY()

public:
	// Set the result.
	UFUNCTION(BlueprintCallable, Category = "AutomationTestToolset")
	bool SetValue(const FAutomationTestRunResults& InValue)
	{
		return MaybeBroadcastSuccessfulCompletion(FAutomationTestRunResults(InValue), Value);
	}

	// Value of the result.
	UPROPERTY(BlueprintReadOnly, Category = "AutomationTestToolset")
	FAutomationTestRunResults Value;
};

/** Automation tests matching a filter. Returned by ListTests. */
USTRUCT(BlueprintType)
struct FAutomationTestListResult
{
	GENERATED_BODY()

	/** Full test paths, capped at the requested Limit. */
	UPROPERTY(BlueprintReadOnly, Category = "AutomationTestToolset")
	TArray<FString> Tests;

	/** Total number of tests matching the filters, ignoring Limit. */
	UPROPERTY(BlueprintReadOnly, Category = "AutomationTestToolset")
	int32 Total = 0;

	/** Number of tests actually included in Tests. */
	UPROPERTY(BlueprintReadOnly, Category = "AutomationTestToolset")
	int32 Returned = 0;
};

/** Lightweight status snapshot of the automation controller. Returned by GetTestStatus. */
USTRUCT(BlueprintType)
struct FAutomationControllerStatus
{
	GENERATED_BODY()

	/** Controller state ("Ready", "Running", or "Disabled"). */
	UPROPERTY(BlueprintReadOnly, Category = "AutomationTestToolset")
	FString State;

	UPROPERTY(BlueprintReadOnly, Category = "AutomationTestToolset")
	int32 NumEnabled = 0;

	UPROPERTY(BlueprintReadOnly, Category = "AutomationTestToolset")
	int32 NumComplete = 0;

	UPROPERTY(BlueprintReadOnly, Category = "AutomationTestToolset")
	int32 NumPassed = 0;

	UPROPERTY(BlueprintReadOnly, Category = "AutomationTestToolset")
	int32 NumFailed = 0;
};

/**
 * Automation test discovery and execution toolset.
 *
 * Wraps the IAutomationControllerManager API (the same backend the Session
 * Frontend uses) to let MCP clients list available tests, run them, and
 * retrieve results.
 *
 * Typical workflow:
 *   1. DiscoverTests() once per session to initialize workers and load the test list.
 *   2. ListTests() to find tests by name or tag.
 *   3. RunTests() with the desired test names.
 *   4. GetTestStatus() / GetTestResults() to monitor and retrieve results.
 *   5. StopTests() to abort if needed.
 */
UCLASS(BlueprintType, MinimalAPI)
class UAutomationTestToolset : public UToolsetDefinition
{
	GENERATED_BODY()

public:

	/** Initialize automation worker discovery and load the test list.
	 * Must be called once before ListTests or RunTests. Takes several seconds
	 * as it discovers the local automation worker and enumerates all registered
	 * tests. Returns an async result that completes with true when tests are
	 * available, or an error if discovery fails.
	 * @param bForceRediscover  When true, bypass the cached report tree and re-poll
	 *   workers. Used after reloading Python test modules mid-session. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "AutomationTestToolset")
	static AUTOMATIONTESTTOOLSET_API UAsyncFunctionResultBool* DiscoverTests(bool bForceRediscover = false);

	/** List available automation tests. Requires DiscoverTests() to have completed.
	 * @param NameFilter  Optional substring filter applied to the test's full path.
	 * @param TagFilter   Optional substring filter applied to the test's tags.
	 * @param Limit       Maximum number of tests to return (0 = unlimited, default 200). */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "AutomationTestToolset")
	static AUTOMATIONTESTTOOLSET_API FAutomationTestListResult ListTests(const FString& NameFilter = TEXT(""), const FString& TagFilter = TEXT(""), int32 Limit = 200);

	/** Run a set of automation tests by name. Requires DiscoverTests() to have completed.
	 * Starts executing the specified tests and returns an async result that
	 * completes with a summary when all tests finish.
	 * @param TestNames  Array of full test paths as returned by ListTests. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Execute"), Category = "AutomationTestToolset")
	static AUTOMATIONTESTTOOLSET_API UToolCallAsyncResultAutomationTestRun* RunTests(const TArray<FString>& TestNames);

	/** Run automation tests selected by a filter expression. Requires DiscoverTests()
	 * to have completed. Much faster than RunTests when targeting a large batch
	 * because the engine narrows the report tree in a single pass instead of
	 * running a per-leaf membership check against the requested name list.
	 *
	 * Filter syntax (multiple expressions joined by '+'):
	 *   "StartsWith:System.Engine"  prefix match against the full test path
	 *   "^Foo"                       prefix anchor (equivalent to StartsWith:)
	 *   "Bar$"                       suffix anchor
	 *   "Substring"                  bare token matches anywhere in the path
	 *   "Group:Smoke"                expand a named group from
	 *                                AutomationControllerSettings ini Groups
	 *
	 * Returns an async result that completes with the same summary shape as RunTests.
	 * @param FilterExpression  Filter expression as described above. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Execute"), Category = "AutomationTestToolset")
	static AUTOMATIONTESTTOOLSET_API UToolCallAsyncResultAutomationTestRun* RunTestsByFilter(const FString& FilterExpression);

	/** Get detailed results for the current or most recent test run.
	 * Requires DiscoverTests() to have completed. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "AutomationTestToolset")
	static AUTOMATIONTESTTOOLSET_API FAutomationTestRunResults GetTestResults();

	/** Get a lightweight status snapshot of the automation controller.
	 * Requires DiscoverTests() to have completed. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "AutomationTestToolset")
	static AUTOMATIONTESTTOOLSET_API FAutomationControllerStatus GetTestStatus();

	/** Stop all currently running tests. Requires DiscoverTests() to have completed.
	 * If a RunTests async result is pending, it will be completed with an error.
	 * @return True if the stop request was issued successfully. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "AutomationTestToolset")
	static AUTOMATIONTESTTOOLSET_API bool StopTests();
};
