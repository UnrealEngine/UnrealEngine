// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/ValueOrError.h"

namespace UE::AIAssistant
{
	struct FAgentConfig;

	// An agent process that speaks a protocol over its standard input and output. The caller
	// handles protocol framing.
	class IAgentProcess
	{
	public:
		virtual ~IAgentProcess() = default;

		// Return true when stdin bytes are queued. Delivery can still fail after acceptance. A
		// write that would leave more than 16 MiB unsent ends the agent instead.
		virtual bool Write(TConstArrayView<uint8> Payload) = 0;

		// Move up to MaxBytes of what the agent wrote to its standard output onto the end of
		// OutBytes, oldest first.
		//
		// Returns the exit code after the agent has ended and its output has all been read.
		// Deliver OutBytes before reporting the exit. Closure by the caller and unavailable exit
		// codes use -1.
		virtual TOptional<int32> ReadOutput(int32 MaxBytes, TArray<uint8>& OutBytes) = 0;

		// End the agent and the descendants the platform can find. Safe to call more than once.
		virtual void Close() = 0;
	};

	// Starts a configured agent or returns a launch error. Tests supply a fake process factory.
	using FAgentProcessFactory =
		TFunction<TValueOrError<TSharedRef<IAgentProcess>, FString>(
			const FAgentConfig& AgentConfig)>;

	// Start the configured agent in the editor's working directory. On Windows, Close() and an
	// editor crash also end descendants in the agent's job. Refuse arguments that the platform's
	// command-line parser, or cmd.exe for a batch file, would change.
	TValueOrError<TSharedRef<IAgentProcess>, FString> LaunchAgentProcess(
		const FAgentConfig& AgentConfig);

	// Join arguments into the one command line FPlatformProcess::CreateProc takes, quoted so the
	// Windows parser splits it back into the same arguments.
	FString BuildQuotedCommandLine(const TArray<FString>& Arguments);
}
