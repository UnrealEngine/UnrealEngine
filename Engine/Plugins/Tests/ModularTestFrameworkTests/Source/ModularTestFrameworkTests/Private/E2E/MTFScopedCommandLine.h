// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Misc/CommandLine.h"
#include "Templates/UnrealTemplate.h"

// Appends args to the process command line for a scope, then puts the exact earlier line back. Game thread only.
// FParse takes the first occurrence of a value, so an arg the command line already carries keeps winning over the one added here.
class FMTFScopedCommandLine
{
public:
	explicit FMTFScopedCommandLine(const FString& ExtraArgs)
		: SavedCommandLine(FCommandLine::Get())
	{
		FCommandLine::Append(*FString::Printf(TEXT(" %ls"), *ExtraArgs));
	}

	~FMTFScopedCommandLine()
	{
		FCommandLine::Set(*SavedCommandLine);
	}

	UE_NONCOPYABLE(FMTFScopedCommandLine);

private:
	FString SavedCommandLine;
};

// True when the process command line carries a worker frame cap, net emulation or WorkerEmulationArgs arg, whose first occurrence would win over the ones a test adds
inline bool HostCommandLineHasWorkerEmulationArgs()
{
	const FString HostLine = FCommandLine::Get();
	return HostLine.Contains(TEXT("MTF.E2E.ServerWorkerFrameCap")) || HostLine.Contains(TEXT("MTF.E2E.ClientWorkerFrameCap")) || HostLine.Contains(TEXT("MTF.E2E.ServerWorkerNetEmulation")) || HostLine.Contains(TEXT("MTF.E2E.ClientWorkerNetEmulation")) || HostLine.Contains(TEXT("MTF.E2E.WorkerEmulationArgs"));
}
