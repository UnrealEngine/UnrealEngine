// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once
#include "Containers/Ticker.h"
#include "Logic/ProcessPipes.h"

enum EProcessOutputType
{
	STDOutput,
	STDErr,
	ProcessInfo,
	ProcessError,
};

DECLARE_DELEGATE_TwoParams(FOnOutputLine, FString /*Output*/, const EProcessOutputType&)
DECLARE_DELEGATE_OneParam(FOnCompleted, const int32 /*Return code*/)

class FProcessWrapper
{
public:
	// InbUsePipes false leaves the child's stdin/stdout/stderr attached to wherever they would go on
	// their own, so a console child prints to its own window. OnOutputLine then receives only this
	// wrapper's own ProcessInfo/ProcessError lines, including the one naming a failed CreateProc, and
	// none of the child's output. Use it for a process whose output this side will not be around to
	// read, and keep the delegate bound to keep those messages.
	FProcessWrapper(const FString& InProcessName, const FString& InPath, const FString& InArgs, const FOnCompleted& InOnCompleted = FOnCompleted(), const FOnOutputLine& InOnOutputLine = FOnOutputLine(), const FString& InWorkingDir = FString(), const bool bLaunchHidden = true, const bool bLaunchReallyHidden = true, const bool bLaunchDetached = false, bool InbOwnsProcessLifetime = true, const bool InbUsePipes = true);
	~FProcessWrapper();
	bool Start(bool bWaitForExit = false);
	void Stop();
	bool IsRunning() const;

	const FString& GetProcessName() const { return ProcessName; }
	const FString& GetExecutable() const { return Path; }
	const FString& GetArgs() const { return Args; }
	uint32 GetProcessId() const { return ProcessId; }

	int32 ExitCode = INT32_MAX;
	float ExecutingTime = 0;
	bool bIsComplete = false;
	bool bStarted = false;
private:
	bool OnTick(float Delta);
	void Cleanup();
	void ReadOutput(bool FlushOutput);
	void ProcessLines(bool bFlushOutput, bool bIsStdErr);
	void OutputLine(FString&& Output, const EProcessOutputType& OutputType);
	
	FString ProcessName;
	FString Path;
	FString Args;
	FString WorkingDir;
	const bool bLaunchesHidden;
	const bool bLaunchesReallyHidden;
	const bool bLaunchDetached;
	const bool bOwnsProcessLifetime;
	const bool bUsePipes;

	TUniquePtr<FProcHandle> ProcessHandle;
	uint32 ProcessId = 0;
	TUniquePtr<FProcessPipes> Pipes;
	FString OutputRemainder;
	FString StdErrOutputRemainder;

	FTSTicker::FDelegateHandle TickerHandle;

	const FOnCompleted OnCompleted = nullptr;
	const FOnOutputLine OnOutputLine = nullptr;
};
