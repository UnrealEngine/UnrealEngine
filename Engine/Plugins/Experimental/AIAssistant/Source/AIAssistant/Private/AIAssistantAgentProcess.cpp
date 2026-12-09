// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AIAssistantAgentProcess.h"

#include "Async/UniqueLock.h"
#include "Containers/StringConv.h"
#include "Containers/StringView.h"
#include "Misc/InteractiveProcess.h"
#include "Misc/Paths.h"
#include "Templates/UniquePtr.h"

#if PLATFORM_MAC
#include <stdlib.h>
#endif

#include "AIAssistantConfig.h"
#include "AIAssistantLog.h"

namespace UE::AIAssistant
{
	namespace
	{
		class FInteractiveAgentProcess final : public IAgentProcess
		{
		public:
			FInteractiveAgentProcess(
				const FString& Command,
				const FString& CommandLine,
				const FInteractiveProcessSettings& Settings,
				const TSharedRef<FStandardErrorTail>& InStandardErrorTail) :
				Process(MakeUnique<FInteractiveProcess>(Command, CommandLine, Settings)),
				StandardErrorTail(InStandardErrorTail)
			{
			}

			bool Launch()
			{
				return Process->Launch();
			}

			// IAgentProcess.
			bool Write(TConstArrayView<uint8> Payload) override
			{
				return Process->Write(Payload);
			}

			TOptional<int32> ReadOutput(int32 MaxBytes, TArray<uint8>& OutBytes) override
			{
				return Process->ReadOutput(MaxBytes, OutBytes);
			}

			FString GetStandardErrorTail() const override
			{
				return StandardErrorTail->ToString();
			}

			void Close() override
			{
				// A launcher can delegate its work to a child process.
				Process->Cancel(true /* InKillTree */);
			}

		private:
			TUniquePtr<FInteractiveProcess> Process;
			// The reader thread's callback shares the lines and can add one after Close().
			TSharedRef<FStandardErrorTail> StandardErrorTail;
		};

		// CreateProc takes a command line, so quote arguments before joining them.
		FString QuoteArgument(const FString& Argument)
		{
			const bool bNeedsQuoting =
				Argument.IsEmpty() ||
				Argument.Contains(TEXT(" ")) ||
				Argument.Contains(TEXT("\t")) ||
				Argument.Contains(TEXT("\""));
			if (!bNeedsQuoting)
			{
				return Argument;
			}
#if !PLATFORM_WINDOWS
			// FindArgumentProblem refuses embedded quotes on these platforms.
			return FString::Printf(TEXT("\"%s\""), *Argument);
#else
			FString Quoted;
			Quoted.AppendChar(TEXT('"'));
			int32 NumPendingBackslashes = 0;
			for (int32 Index = 0; Index < Argument.Len(); ++Index)
			{
				const TCHAR Character = Argument[Index];
				if (Character == TEXT('\\'))
				{
					++NumPendingBackslashes;
					continue;
				}
				// Backslashes only mean anything to the parser immediately before a quote, where
				// each pair collapses into one. Doubling the run keeps every backslash literal,
				// and the odd one out is what escapes the quote.
				const int32 NumBackslashes = Character == TEXT('"')
					? NumPendingBackslashes * 2 + 1
					: NumPendingBackslashes;
				for (int32 Repeat = 0; Repeat < NumBackslashes; ++Repeat)
				{
					Quoted.AppendChar(TEXT('\\'));
				}
				NumPendingBackslashes = 0;
				Quoted.AppendChar(Character);
			}
			// The closing quote is a quote too, so a trailing run is doubled for the same reason.
			for (int32 Repeat = 0; Repeat < NumPendingBackslashes * 2; ++Repeat)
			{
				Quoted.AppendChar(TEXT('\\'));
			}
			Quoted.AppendChar(TEXT('"'));
			return Quoted;
#endif
		}

		// Return why an argument would not reach the agent unchanged.
		TOptional<FString> FindArgumentProblem(const FString& Command, const FString& Argument)
		{
#if PLATFORM_WINDOWS
			// CreateProcess runs a batch file through cmd.exe, which reads these as operators or
			// variable references and does not honor backslash-escaped quotes.
			if (Command.EndsWith(TEXT(".cmd")) || Command.EndsWith(TEXT(".bat")))
			{
				for (const TCHAR Character : FStringView(TEXT("&|<>^%\"\r\n")))
				{
					if (Argument.Contains(FStringView(&Character, 1)))
					{
						return FString::Printf(
							TEXT("has the character '%c', which cmd.exe would interpret"), Character);
					}
				}
			}
#else
			// The Unix and Mac parsers cannot escape a double quote.
			if (Argument.Contains(TEXT("\"")))
			{
				return FString(TEXT("has a double quote in it, which this platform cannot pass to "
					"a program"));
			}
#endif
#if PLATFORM_MAC
			// The Mac parser splits the command line at every space and rejoins quoted pieces with
			// one space.
			if (Argument.StartsWith(TEXT(" ")) || Argument.EndsWith(TEXT(" ")) ||
				Argument.Contains(TEXT("  ")))
			{
				return FString(TEXT("has leading, trailing or repeated spaces, which this platform "
					"cannot pass to a program"));
			}
#endif
			return {};
		}
	}

	const int32 FStandardErrorTail::MaxLines = 20;
	const int32 FStandardErrorTail::MaxCharacters = 4096;

	void FStandardErrorTail::Add(const FString& Line)
	{
		UE::TUniqueLock Lock(Mutex);
		Lines.Add(Line);
		NumCharacters += Line.Len();
		while (Lines.Num() > MaxLines || (NumCharacters > MaxCharacters && Lines.Num() > 1))
		{
			NumCharacters -= Lines[0].Len();
			Lines.RemoveAt(0);
		}
	}

	FString FStandardErrorTail::ToString() const
	{
		UE::TUniqueLock Lock(Mutex);
		return FString::Join(Lines, TEXT("\n"));
	}

	FString BuildQuotedCommandLine(const TArray<FString>& Arguments)
	{
		TArray<FString> QuotedArguments;
		QuotedArguments.Reserve(Arguments.Num());
		for (const FString& Argument : Arguments)
		{
			QuotedArguments.Add(QuoteArgument(Argument));
		}
		return FString::Join(QuotedArguments, TEXT(" "));
	}

	FAgentConfig AddProgramDirectoryToPath(const FAgentConfig& AgentConfig, const FString& PathVariable)
	{
#if PLATFORM_MAC
		// FPaths::GetPath returns empty for a name or a program in the root directory.
		// Empty PATH entries name the working directory, and relative entries resolve against it.
		const FString Directory = FPaths::GetPath(AgentConfig.Command);
		if (!AgentConfig.Command.StartsWith(TEXT("/")) || Directory.IsEmpty())
		{
			return AgentConfig;
		}
		// When PATH is unset, execvp and the shell use their default search paths.
		TArray<FString> PathDirectories;
		PathVariable.ParseIntoArray(PathDirectories, TEXT(":"));
		if (PathVariable.IsEmpty() || PathDirectories.Contains(Directory))
		{
			return AgentConfig;
		}
		// Before the program name, env treats an argument containing '=' as an assignment.
		// PATH treats ':' as a separator between directories.
		if (AgentConfig.Command.Contains(TEXT("=")) || Directory.Contains(TEXT(":")))
		{
			return AgentConfig;
		}
		FAgentConfig WithPath;
		WithPath.Command = TEXT("/usr/bin/env");
		WithPath.Arguments = {TEXT("PATH=") + PathVariable + TEXT(":") + Directory, AgentConfig.Command};
		for (const FString& Argument : WithPath.Arguments)
		{
			if (FindArgumentProblem(WithPath.Command, Argument).IsSet())
			{
				return AgentConfig;
			}
		}
		WithPath.Arguments.Append(AgentConfig.Arguments);
		return WithPath;
#else
		(void)PathVariable;
		return AgentConfig;
#endif
	}

	TValueOrError<TSharedRef<IAgentProcess>, FString> LaunchAgentProcess(
		const FAgentConfig& AgentConfig)
	{
		for (int32 Index = 0; Index < AgentConfig.Arguments.Num(); ++Index)
		{
			if (const TOptional<FString> Problem =
					FindArgumentProblem(AgentConfig.Command, AgentConfig.Arguments[Index]))
			{
				return MakeError(FString::Printf(
					TEXT("Argument %d of the agent %s."), Index + 1, *Problem.GetValue()));
			}
		}
		FInteractiveProcessSettings Settings;
		// WorkingDirectory stays empty to inherit the editor's. Using the project directory would
		// let project files shadow programs that a .cmd launcher invokes by name, such as node.
		Settings.bQueueOutput = true;
		Settings.bEndDescendantsWithOwner = true;
		const TSharedRef<FStandardErrorTail> StandardErrorTail = MakeShared<FStandardErrorTail>();
		Settings.OnErrorLine = [StandardErrorTail](const FString& Line) -> void
		{
			// Agent diagnostics can include user prompts, so log them only at Verbose.
			UE_LOGF(LogAIAssistant, Verbose, "Agent standard error: %ls", *Line);
			StandardErrorTail->Add(Line);
		};
		FAgentConfig WithPath = AgentConfig;
#if PLATFORM_MAC
		// CreateProc resolves bundles and reports missing programs as launch errors.
		if (FPaths::FileExists(AgentConfig.Command))
		{
			// On Mac, FPlatformMisc::GetEnvironmentVariable decodes PATH as ANSI.
			// Decode UTF-8 to preserve non-ASCII directory names.
			WithPath = AddProgramDirectoryToPath(AgentConfig, FString(UTF8_TO_TCHAR(getenv("PATH"))));
		}
#endif
		const TSharedRef<FInteractiveAgentProcess> Process = MakeShared<FInteractiveAgentProcess>(
			WithPath.Command, BuildQuotedCommandLine(WithPath.Arguments), Settings, StandardErrorTail);
		if (!Process->Launch())
		{
			// FInteractiveProcess logs why.
			return MakeError(
				FString::Printf(TEXT("Could not start \"%s\"."), *AgentConfig.Command));
		}
		UE_LOGF(LogAIAssistant, Log, "Started the agent \"%ls\".", *AgentConfig.Command);
		return MakeValue(StaticCastSharedRef<IAgentProcess>(Process));
	}
}
