// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_EDITOR

#include "Tests/PCGTestsCommon.h"

#include "PCGData.h"

#include "Templates/Function.h"

class FAutomationTestBase;
class UPCGGraph;
class UPCGNode;

namespace PCGGPUTestCommon
{
	/**
	 * Verifies DataCollection contains exactly one item, then calls Validator on it.
	 * Returns false (with a logged failure) if the count check fails, otherwise returns
	 * whatever Validator returns.
	 */
	bool ValidateSingleTaggedData(FAutomationTestBase* Test, const FPCGDataCollection& DataCollection, TFunctionRef<bool(const FPCGTaggedData&)> Validator);
}

/** Parameters for FPCGGPUGraphTestRunner::Execute(). */
struct FPCGGPUGraphTestRunnerParams
{
	FAutomationTestBase* Test = nullptr;
	TArray<UPCGNode*> CollectOutputDataForNodes;

	/** If true (default), UPCGProxyForGPUData outputs are read back to CPU before being added to OutNodeData. */
	bool bReadbackGPUData = true;
};

/**
 * Helper for writing GPU PCG automation tests.
 *
 * Handles all boilerplate: actor/component setup, bounds, graph creation, executor scheduling, tick/execute/FlushWork loop,
 * and GPU->CPU readback.
 *
 * Usage:
 *   1. Construct FPCGGPUGraphTestRunner.
 *   2. Add nodes to FPCGGPUGraphTestRunner::Graph and wire them.
 *   3. Specify for which nodes the test runner should collect the output data collections from (FPCGGPUGraphTestRunnerParams::CollectOutputDataForNodes).
 *   4. Call Runner.Execute(), if it returns true it completed.
 *   5. Verify OutNodeData in the test body.
 */
struct FPCGGPUGraphTestRunner
{
	PCGTestsCommon::FTestData TestData;
	UPCGGraph* Graph = nullptr;

	/** Sets up the test actor (with valid bounds), PCG component, and graph. */
	FPCGGPUGraphTestRunner();

	/**
	 * Runs the graph to completion, reads back (if Params.bReadbackGPUData) all
	 * UPCGProxyForGPUData from each specified node's output to CPU data, and fills OutNodeData.
	 * Logs test failures via Params.Test on error. Returns true if everything succeeded.
	 */
	bool Execute(const FPCGGPUGraphTestRunnerParams& Params, TArray<FPCGDataCollection>& OutNodeData);
};

#endif // WITH_EDITOR
