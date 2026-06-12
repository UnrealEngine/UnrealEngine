// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Logging/LogMacros.h"

class IProcessSentinel;

DECLARE_LOG_CATEGORY_EXTERN(LogUnrealConsole, Log, All);

/**
 * Top-level program object for UnrealConsole. Owns the lifecycle of the
 * minimal engine subset we initialize, and dispatches between the available
 * run modes (-daemon TCP listener, -interactive via stdin, -run=<Commandlet>,
 * legacy import pipeline).
 *
 * Startup() and Shutdown() live in UnrealConsole.cpp.
 * Run() and its helpers live in UnrealConsoleRun.cpp.
 */
class FUnrealConsole
{
public:
	void Startup(int32 ArgC, TCHAR* ArgV[]);
	int Run();
	void Shutdown();

	// Run a commandlet from a command line containing -run=<Commandlet> [args].
	// Static and free of member state so MCP toolsets (UCHostToolset::RunCommandlet /
	// RunPython) can drive the same commandlet path the -daemon and -interactive loops
	// use. OutCapturedDiagnostics, when non-null, collects Warning/Error/Fatal log
	// lines emitted during the run.
	static int RunCommandletFromCmdLine(const FString& CmdLine, TArray<FString>* OutCapturedDiagnostics = nullptr);

private:
	int RunDaemon(const FString& StartupCommandLine);
	int RunInteractive(const FString& StartupCommandLine);
	int RunMcpIdle();

	// Sentinel marker for -mcp mode: a file other processes (the asset skills) read to
	// discover the live server's port/url/pid. Held for the process lifetime; the OS
	// auto-deletes it on exit or crash (Windows FILE_FLAG_DELETE_ON_CLOSE), so its mere
	// existence means the server is alive. The -daemon path writes its own marker instead.
	TSharedPtr<IProcessSentinel> McpSentinel;
};
