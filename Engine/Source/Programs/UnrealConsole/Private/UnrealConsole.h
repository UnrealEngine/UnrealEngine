// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Logging/LogMacros.h"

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

private:
	int RunDaemon(const FString& StartupCommandLine);
	int RunInteractive(const FString& StartupCommandLine);
	int RunCommandletFromCmdLine(const FString& CmdLine, TArray<FString>* OutCapturedDiagnostics = nullptr);
};
