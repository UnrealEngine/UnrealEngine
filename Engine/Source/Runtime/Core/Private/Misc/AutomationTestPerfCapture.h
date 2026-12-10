// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "Templates/SharedPointer.h"

#if CSV_PROFILER

class FString;
class IAutomationLatentCommand;

/**
 * Wraps each automation test that does latent work in its own CSV Profiler capture.
 *
 * Captures are written to Saved/Profiling/CSV/Automation, one file per test, and carry the test's
 * full path as 'testname' metadata. That metadata is how a capture is attributed to a test.
 *
 * Nothing happens unless Automation.CapturePerfMetrics is set, and the whole subsystem compiles out
 * without CSV_PROFILER.
 *
 * The capture is driven by two latent commands so that it spans the test's latent work rather than
 * just the synchronous part of RunTest(). Pairing them is left to the test framework, which owns the
 * latent command queue and is the only thing that can tell whether a test enqueued any work.
 */
namespace UE::AutomationTest::PerfCapture
{
	/** Whether captures are switched on and the capture directory can be written. */
	bool IsEnabled();

	/**
	 * Creates the command that holds the test until the capture requested by RequestCapture has opened.
	 * Enqueue it ahead of the test's own latent commands. It completes at once if no capture was requested.
	 *
	 * @param FullTestPath - Full path of the test to capture.
	 *
	 * @return the new capture command to enqueue for deferred execution
	 */
	TSharedRef<IAutomationLatentCommand> CreateBeginCommand(const FString& FullTestPath);

	/**
	 * Asks the CSV Profiler for a capture of the test, unless it is already busy with one.
	 * The profiler only acts on this at the start of the next frame.
	 *
	 * @param FullTestPath - Full path of the test to capture.
	 */
	void RequestCapture(const FString& FullTestPath);

	/**
	 * Creates the command that ends the capture and holds the test until it has finished writing.
	 *
	 * @return the new capture command to enqueue for deferred execution
	 */
	TSharedRef<IAutomationLatentCommand> CreateEndCommand();

	/** Abandons the current test capture requested. */
	void Abandon();

	/**
	 * Builds the capture filename for a test.
	 *
	 * @param FullTestPath - Full path of the test.
	 * 
	 * @return the valid filename of the specified test
	 */
	FString MakeFileName(const FString& FullTestPath);
}

#endif // CSV_PROFILER
