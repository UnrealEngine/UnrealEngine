// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

namespace UE::InsightsMCP::CliFatalError
{
	/**
	 * CLI mode, which runs no PreInit (which sets up the engine's error device and crash handling): a fatal error (a
	 * failed check or verify, a fatal log, an unhandled exception on Windows, a crash signal on Linux and Mac) writes what
	 * stdout still buffers, so the records made so far reach the reader, then the error and its callstack on stderr, and
	 * in the -abslog file given bLogFile. The process then ends with the exit code of a fatal error (3, or 1 on Linux),
	 * with the exception's code on Windows, or by the signal on Linux and Mac. SIGTERM keeps its default action.
	 */
	void Install(bool bLogFile);

	/**
	 * For the tests: UNREAL_INSIGHTS_MCP_TEST_FATAL=fatal (a fatal error, as a failed check gives) or crash (a null pointer
	 * write on an engine thread, as the analysis runs on one) ends the CLI that way, once its export is done. Never
	 * inlined: the test looks for this function in the fatal error's callstack.
	 */
	FORCENOINLINE void TriggerTestFatalError();
}
