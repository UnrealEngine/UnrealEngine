// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ShellToolset.h"

#include "HAL/PlatformProcess.h"
#include "Templates/Function.h"
#include "Templates/ValueOrError.h"

namespace UE::ShellToolset
{
	void InitializeAsyncExecution();
	void ShutdownAsyncExecution();
}

namespace UE::ShellToolset::Private
{
	bool StopProcess(FProcHandle& ProcessHandle);
	void TickProcessCleanup();
	TValueOrError<FShellExecutionResult, FString> ExecuteProcess(const FString& Executable, const FString& Arguments, const FString& WorkingDirectory, int32 TimeoutMilliseconds, TFunctionRef<bool()> IsCanceled, TFunctionRef<bool(FProcHandle&)> StopProcessFunction = StopProcess, FString ScriptPath = {});
}
