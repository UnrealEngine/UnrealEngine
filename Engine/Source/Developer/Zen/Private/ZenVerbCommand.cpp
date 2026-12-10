// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ZenVerbCommand.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Logging/StructuredLog.h"
#include "Memory/SharedBuffer.h"
#include "Misc/App.h"
#include "Misc/Char.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Serialization/CompactBinaryValidation.h"

#include <atomic>

#if PLATFORM_WINDOWS
#	include "Windows/AllowWindowsPlatformTypes.h"
#	include <Windows.h>
#	include "Windows/HideWindowsPlatformTypes.h"
#	include <dbghelp.h>
#endif

namespace UE::Zen
{

DEFINE_LOG_CATEGORY(LogZenServiceInstance);

#if PLATFORM_WINDOWS

static FString WriteMiniDump(HANDLE ProcessHandle, const FString& ExeName, const FString& OutputFolderPath)
{
	const FDateTime Now = FDateTime::Now();
	const FString Timestamp = Now.ToString(TEXT("%Y%m%d_%H%M%S"));
	FString FileName = FString::Printf(TEXT("%s_Dump_%s.dmp"), *ExeName, *Timestamp);

	FString DumpPath = FPaths::Combine(OutputFolderPath, FileName);

	HANDLE FileHandle = ::CreateFile(*DumpPath, GENERIC_WRITE, FILE_SHARE_WRITE, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
	if (FileHandle != INVALID_HANDLE_VALUE)
	{
		MINIDUMP_TYPE MinidumpType = (MINIDUMP_TYPE)(MiniDumpWithFullMemory | MiniDumpWithFullMemoryInfo | MiniDumpWithHandleData | MiniDumpWithThreadInfo);

		const BOOL Result = MiniDumpWriteDump(ProcessHandle, GetProcessId(ProcessHandle), FileHandle, MinidumpType, NULL, NULL, NULL);
		CloseHandle(FileHandle);
		if (Result)
		{
			return DumpPath;
		}
	}
	return FString{};
}

#endif

bool RunZenUtility(const FString& UtilityPath,
	const FString&				 CommandLine,
	FString&					 Output,
	int&						 ReturnCode,
	double						 MaxWaitSecondsOverride,
	bool*						 bOutAbandoned,
	bool						 bQuietLaunchLog,
	bool						 bStallDump,
	bool						 bWaitThroughEngineExit)
{
	if (bOutAbandoned != nullptr)
	{
		*bOutAbandoned = false;
	}
	// Absolute CLI paths and elevation wrappers need no additional path resolution.
	bool bLaunchDetached = true;
	bool bLaunchHidden = true;
	bool bLaunchReallyHidden = true;
	uint32* OutProcessID = nullptr;
	int32 PriorityModifier = 0;
	void* PipeWriteChild = nullptr;
	void* PipeReadChild = nullptr;

	// Include the thread name to expose accidental UI-thread process launches.
	if (bQuietLaunchLog)
	{
		UE_LOGF(LogZenServiceInstance,
				Verbose,
				"Launching zen utility '%ls %ls' [%ls].",
				*UtilityPath,
				*CommandLine,
				IsInGameThread() ? TEXT("game thread") : TEXT("background"));
	}
	else
	{
		UE_LOGF(LogZenServiceInstance,
				Display,
				"Launching zen utility '%ls %ls' [%ls].",
				*UtilityPath,
				*CommandLine,
				IsInGameThread() ? TEXT("game thread") : TEXT("background"));
	}

	if (!FPlatformProcess::CreatePipe(PipeReadChild, PipeWriteChild))
	{
		UE_LOGF(LogZenServiceInstance, Warning, "Failed to create pipes for Zen child process - output may be incomplete");
	}

	FProcHandle ZenUtilProc = FPlatformProcess::CreateProc(
		*UtilityPath,
		*CommandLine,
		bLaunchDetached,
		bLaunchHidden,
		bLaunchReallyHidden,
		OutProcessID,
		PriorityModifier,
		/*OptionalWorkingDirectory*/ nullptr,
		PipeWriteChild);

	ON_SCOPE_EXIT
	{
		FPlatformProcess::ClosePipe(PipeReadChild, PipeWriteChild);
	};

	if (!ZenUtilProc.IsValid())
	{
		UE_LOGF(LogZenServiceInstance, Warning, "Failed to launch zen utility '%ls %ls'", *UtilityPath, *CommandLine);
		return false;
	}

	bool DumpWritten = false;

	const double DefaultMaxWaitDuration = FApp::IsUnattended() ? 25.0 : 8.0;
	double		 MaxWaitDuration		= MaxWaitSecondsOverride > 0.0 ? MaxWaitSecondsOverride : DefaultMaxWaitDuration;

	Output.Reset();
	// Convert after collection so reads cannot split UTF-8 sequences.
	TArray<uint8> OutputBytes;
	auto		  DrainPipe = [&OutputBytes, PipeReadChild]()
	{
		// Read until empty; platform pipe reads may cap a single read.
		TArray<uint8> Chunk;
		while (FPlatformProcess::ReadPipeToArray(PipeReadChild, Chunk))
		{
			OutputBytes.Append(Chunk);
		}
	};
	auto ConvertOutput = [&OutputBytes, &Output]()
	{
		const FUTF8ToTCHAR Converted(reinterpret_cast<const UTF8CHAR*>(OutputBytes.GetData()), OutputBytes.Num());
		Output = FString::ConstructFromPtrSize(Converted.Get(), Converted.Length());
	};
	ON_SCOPE_EXIT
	{
		ConvertOutput();
	};

	// Budgeted lifecycle waits are not query stalls.
	const bool	 bExpectedSlow				 = MaxWaitDuration > DefaultMaxWaitDuration;
	const double StillWaitingIntervalSeconds = bExpectedSlow ? 10.0 : 5.0;
	double		 NextStillWaitingLogSeconds	 = bExpectedSlow ? 10.0 : 2.0;
	const uint64 StartTime = FPlatformTime::Cycles64();
	while (FPlatformProcess::IsProcRunning(ZenUtilProc))
	{
		// Drain during the wait so a full output pipe cannot deadlock the child.
		DrainPipe();

		// Abandon shutdown waits so the thread pool can drain; zen ignores broken-pipe writes and completes independently.
		if (!bWaitThroughEngineExit && !IsInGameThread() && IsEngineExitRequested())
		{
			UE_LOGF(LogZenServiceInstance, Display, "Abandoning wait for zen utility: engine exit requested. The process is left to complete on its own.");
			FPlatformProcess::CloseProc(ZenUtilProc);
			if (bOutAbandoned != nullptr)
			{
				*bOutAbandoned = true;
			}
			return false;
		}

		double Duration = FPlatformTime::ToSeconds64(FPlatformTime::Cycles64() - StartTime);
		if (Duration >= 2.0)
		{
			// Query stall detection precedes unattended expiry; lifecycle stalls use their explicit budget.
			if (bStallDump && Duration > (bExpectedSlow ? MaxWaitDuration - 2.0 : 15.0))
			{
#if PLATFORM_WINDOWS
				// Rate-limit across invocations so sliced/concurrent waits do not dump the same stall repeatedly.
				static std::atomic<int64> LastDumpCycles{0};
				constexpr double DumpCooldownSeconds = 300.0;
				int64		 LastDump  = LastDumpCycles.load(std::memory_order_relaxed);
				const int64	 NowCycles = int64(FPlatformTime::Cycles64());
				if (!DumpWritten
					&& (LastDump == 0 || FPlatformTime::ToSeconds64(uint64(NowCycles) - uint64(LastDump)) >= DumpCooldownSeconds)
					&& LastDumpCycles.compare_exchange_strong(LastDump, NowCycles, std::memory_order_relaxed))
				{
					const FString ZenExeName = FPaths::GetBaseFilename(UtilityPath);
					const FString AutomationToolSavedDir = FPaths::Combine(FPaths::ConvertRelativePathToFull(FPaths::EngineDir()), TEXT("Programs"), TEXT("AutomationTool"), TEXT("Saved"), TEXT("Logs"));
					const FString DumpPath = WriteMiniDump(ZenUtilProc.Get(), ZenExeName, AutomationToolSavedDir);
					if (DumpPath.IsEmpty())
					{
						UE_LOGF(LogZenServiceInstance, Warning, "Zen utility process has been running for %.1lf seconds without completing, failed to write minidump for zen utility to %ls", Duration, *AutomationToolSavedDir);
					}
					else
					{
						UE_LOGF(LogZenServiceInstance, Warning, "Zen utility process has been running for %.1lf seconds without completing, wrote minidump for zen utility to %ls", Duration, *DumpPath);
					}
					DumpWritten = true;
				}
#endif
			}

			if (Duration >= MaxWaitDuration)
			{
				UE_LOGF(LogZenServiceInstance, Warning, "Zen utility process has been running for %.1lf seconds without completing, aborting.", Duration);
				FPlatformProcess::TerminateProc(ZenUtilProc);
				FPlatformProcess::CloseProc(ZenUtilProc);
				// zen is killed, but a zenserver it already spawned survives the terminate.
				if (bOutAbandoned != nullptr)
				{
					*bOutAbandoned = true;
				}
				return false;
			}
			if (Duration >= NextStillWaitingLogSeconds)
			{
				if (bQuietLaunchLog)
				{
					UE_LOGF(LogZenServiceInstance, Verbose, "Zen utility process has been running for %.1lf seconds without completing, still waiting...", Duration);
				}
				else
				{
					UE_LOGF(LogZenServiceInstance, Display, "Zen utility process has been running for %.1lf seconds without completing, still waiting...", Duration);
				}
				NextStillWaitingLogSeconds = Duration + StillWaitingIntervalSeconds;
			}
			FPlatformProcess::Sleep(1.0f);
		}
		else if (Duration >= 0.2f)
		{
			FPlatformProcess::Sleep(0.1f);
		}
		else
		{
			FPlatformProcess::Sleep(0.05f);
		}
	}

	double Duration = FPlatformTime::ToSeconds64(FPlatformTime::Cycles64() - StartTime);

	bool GetReturnCodeSucceeded = FPlatformProcess::GetProcReturnCode(ZenUtilProc, &ReturnCode);
	DrainPipe();
	ConvertOutput();

	if (Output.IsEmpty())
	{
		// Result-file verbs can succeed silently; polling must not warn on empty console output.
		UE_LOGF(LogZenServiceInstance, Verbose, "Zen utility process completed after %.3lf seconds but no output was available", Duration);
	}

	FPlatformProcess::CloseProc(ZenUtilProc);

	if (GetReturnCodeSucceeded)
	{
		UE_LOGF(LogZenServiceInstance, Verbose, "Ran Zen utility %ls, got return code %d. Output:\n%ls", *CommandLine, ReturnCode, *Output);
		return true;
	}
	else
	{
		UE_LOGF(LogZenServiceInstance, Warning, "Zen utility process completed after %.3lf seconds but failed to fetch return code of process", Duration);
		return false;
	}
}

#if WITH_LOW_LEVEL_TESTS
static TFunction<TOptional<bool>(const FString&, int&, bool&)> ElevatedUtilityFilterForTesting;

void SetElevatedUtilityFilterForTesting(TFunction<TOptional<bool>(const FString& CommandLine, int& ReturnCode, bool& bAbandoned)> Filter)
{
	ElevatedUtilityFilterForTesting = MoveTemp(Filter);
}
#endif

bool RunZenUtilityElevated(const FString& UtilityPath, const FString& CommandLine, FString& Output, int& ReturnCode, const FString& PassthroughArgs, bool* bOutAbandoned)
{
#if WITH_LOW_LEVEL_TESTS
	if (ElevatedUtilityFilterForTesting)
	{
		bool bAbandoned = false;
		if (const TOptional<bool> Completed = ElevatedUtilityFilterForTesting(CommandLine, ReturnCode, bAbandoned); Completed.IsSet())
		{
			if (bOutAbandoned != nullptr)
			{
				*bOutAbandoned = bAbandoned;
			}
			return *Completed;
		}
	}
#endif
	FString ElevatedCommandLine;
	FString ElevatedUtilityPath;

#if PLATFORM_WINDOWS
	ElevatedUtilityPath = UtilityPath;
	ElevatedCommandLine = CommandLine + TEXT(" --allow-elevation ");
#endif
#if PLATFORM_LINUX
	// pkexec receives the CLI path as an argument, so spaces require quoting.
	ElevatedCommandLine = FString::Printf(TEXT("\"%s\" %s"), *UtilityPath, *CommandLine);
	ElevatedUtilityPath = TEXT("pkexec");
#endif
#if PLATFORM_MAC
	ElevatedUtilityPath = UtilityPath;
	ElevatedCommandLine = CommandLine;
#endif

	if (!PassthroughArgs.IsEmpty())
	{
		ElevatedCommandLine += TEXT(" -- ") + PassthroughArgs;
	}

	// The budget covers the elevation prompt. Terminating at the budget kills the launcher only: an
	// elevated helper past its prompt finishes on its own, outside the caller's locks.
	constexpr double ElevationPromptSeconds = 300.0;
	return RunZenUtility(ElevatedUtilityPath, ElevatedCommandLine, Output, ReturnCode, ElevationPromptSeconds, bOutAbandoned, /*bQuietLaunchLog*/ false, /*bStallDump*/ false, /*bWaitThroughEngineExit*/ true);
}

// Missing, empty and malformed files all mean no result.
static bool ReadZenResultFile(const FString& ResultFilePath, FCbObject& OutResult)
{
	TArray64<uint8> Bytes;
	if (!FFileHelper::LoadFileToArray(Bytes, *ResultFilePath) || Bytes.IsEmpty())
	{
		return false;
	}

	FSharedBuffer Buffer = MakeSharedBufferFromArray(MoveTemp(Bytes));
	if (const ECbValidateError Error = ValidateCompactBinary(Buffer, ECbValidateMode::Default); Error != ECbValidateError::None)
	{
		UE_LOGF(LogZenServiceInstance, Warning, "Zen result file '%ls' is malformed, validation error 0x%08x", *ResultFilePath, uint32(Error));
		return false;
	}

	// Validation proves a well-formed field of some type; only an object may be viewed as one.
	if (!FCbFieldView(Buffer.GetData()).IsObject())
	{
		UE_LOGF(LogZenServiceInstance, Warning, "Zen result file '%ls' is not a compact binary object", *ResultFilePath);
		return false;
	}

	OutResult = FCbObject(MoveTemp(Buffer));
	return true;
}

static void LogZenVerbCompletion(const FZenVerbOutcome& Outcome, double DurationSeconds, bool bReadResult, bool bQuiet)
{
	// Completion logs distinguish a failed action from one never dispatched.
	if (Outcome.bCompleted && bQuiet)
	{
		UE_LOGF(LogZenServiceInstance,
				Verbose,
				"Zen verb completed in %.2fs: exit code %d%ls",
				DurationSeconds,
				Outcome.ReturnCode,
				bReadResult ? (Outcome.HasResult() ? TEXT(", result read") : TEXT(", no result")) : TEXT(""));
	}
	else if (Outcome.bCompleted)
	{
		UE_LOGF(LogZenServiceInstance,
				Display,
				"Zen verb completed in %.2fs: exit code %d%ls",
				DurationSeconds,
				Outcome.ReturnCode,
				bReadResult ? (Outcome.HasResult() ? TEXT(", result read") : TEXT(", no result")) : TEXT(""));
	}
	else
	{
		UE_LOGF(LogZenServiceInstance,
				Warning,
				"Zen verb did not complete after %.2fs (%ls)",
				DurationSeconds,
				Outcome.bAbandoned ? TEXT("aborted or abandoned; zen may still be running") : TEXT("failed to launch or lost its exit code"));
	}
}

bool RefuseInvalidPath(const FZenVerbCommand& Command)
{
	if (Command.GetInvalidPath().IsEmpty())
	{
		return false;
	}
	UE_LOGF(LogZenServiceInstance, Error, "Not running zen: the path '%ls' contains a double quote, which cannot be passed as one argument", *Command.GetInvalidPath());
	return true;
}

FZenVerbOutcome RunZenVerbForExitCode(const FString& UtilityPath, const FZenVerbCommand& Command)
{
	const double	StartSeconds = FPlatformTime::Seconds();
	FZenVerbOutcome Outcome;
	if (RefuseInvalidPath(Command))
	{
		return Outcome;
	}
	Outcome.bCompleted =
		RunZenUtility(UtilityPath, Command.ToString(), Outcome.ConsoleOutput, Outcome.ReturnCode, Command.GetBudgetSeconds(), &Outcome.bAbandoned, Command.IsQuietLogging(), /*bStallDump*/ true, Command.WaitsThroughEngineExit());
	LogZenVerbCompletion(Outcome, FPlatformTime::Seconds() - StartSeconds, /*bReadResult*/ false, Command.IsQuietLogging());
	return Outcome;
}

// attach rejects --output-path; only result-producing verbs use this path.
FZenVerbOutcome RunZenVerbForResult(const FString& UtilityPath, const FZenVerbCommand& Command)
{
	const double StartSeconds = FPlatformTime::Seconds();
	if (RefuseInvalidPath(Command))
	{
		return FZenVerbOutcome();
	}

	FString ResultFilePath = FPaths::CreateTempFilename(FPlatformProcess::UserTempDir(), TEXT("ZenVerb"), TEXT(".cbo"));
	FPaths::MakePlatformFilename(ResultFilePath);
	// Non-Windows temp paths come from the environment, outside PathOption validation.
	int32 QuoteIndex = INDEX_NONE;
	if (ResultFilePath.FindChar(TEXT('"'), QuoteIndex))
	{
		UE_LOGF(LogZenServiceInstance, Error, "Not running zen: the path '%ls' contains a double quote, which cannot be passed as one argument", *ResultFilePath);
		return FZenVerbOutcome();
	}
	ON_SCOPE_EXIT
	{
		IFileManager::Get().Delete(*ResultFilePath, false, false, true);
	};

	FZenVerbOutcome Outcome;
	Outcome.bCompleted = RunZenUtility(UtilityPath,
		Command.ToString(TEXTVIEW("--output-path"), ResultFilePath),
		Outcome.ConsoleOutput,
		Outcome.ReturnCode,
		Command.GetBudgetSeconds(),
		&Outcome.bAbandoned,
		Command.IsQuietLogging(),
		/*bStallDump*/ true,
		Command.WaitsThroughEngineExit());

	// A unique path prevents stale results; failures may still write useful structured diagnostics.
	if (Outcome.bCompleted)
	{
		Outcome.bHasResult = ReadZenResultFile(ResultFilePath, Outcome.Result);
	}

	LogZenVerbCompletion(Outcome, FPlatformTime::Seconds() - StartSeconds, /*bReadResult*/ true, Command.IsQuietLogging());

	// Result writes can fail independently of the exit code.
	if (Outcome.Succeeded() && !Outcome.bHasResult)
	{
		UE_LOGF(LogZenServiceInstance,
			Warning,
			"Zen verb succeeded but recorded no result. Output: %ls",
			Outcome.ConsoleOutput.IsEmpty() ? TEXT("<none>") : *Outcome.ConsoleOutput);
	}

	return Outcome;
}

FString ZenResultString(FCbFieldView Field)
{
	return FString(FUTF8ToTCHAR(Field.AsString()));
}

static FZenInstance ParseZenInstance(FCbFieldView Entry)
{
	FZenInstance Instance;
	Instance.Pid	   = Entry["pid"].AsUInt32();
	Instance.Port	   = uint16(Entry["port"].AsUInt32());
	Instance.bReady	   = Entry["ready"].AsBool();
	Instance.DataPath  = ZenResultString(Entry["data"]);
	Instance.SessionId = Entry["session_id"].AsObjectId();
	return Instance;
}

EZenHolderPhase ParseZenHolderPhase(FUtf8StringView State)
{
	if (State == UTF8TEXTVIEW("initializing"))
	{
		return EZenHolderPhase::Initializing;
	}
	if (State == UTF8TEXTVIEW("running"))
	{
		return EZenHolderPhase::Running;
	}
	if (State == UTF8TEXTVIEW("shutdown"))
	{
		return EZenHolderPhase::ShuttingDown;
	}
	return EZenHolderPhase::Unknown;
}

FZenStatusReport ParseZenStatusReport(const FCbObject& Result)
{
	FZenStatusReport Report;
	for (FCbFieldView Entry : Result["instances"])
	{
		Report.Instances.Add(ParseZenInstance(Entry));
	}
	Report.Inaccessible = Result["inaccessible"].AsInt32();
	Report.LockError	= ZenResultString(Result["lock_error"]);
	Report.StateError	= ZenResultString(Result["state_error"]);
	return Report;
}

TOptional<FZenServiceStatusResult> ParseZenServiceStatusResult(FCbObjectView Result)
{
	if (!Result["installed"].IsBool())
	{
		return {};
	}
	FZenServiceStatusResult Status;
	Status.bInstalled  = Result["installed"].AsBool();
	Status.bRunning	   = Result["running"].AsBool();
	Status.bStarting   = ZenResultString(Result["state"]) == TEXT("Starting");
	Status.Port		   = uint16(Result["port"].AsUInt32());
	Status.Executable  = ZenResultString(Result["executable"]);
	Status.CommandLine = ZenResultString(Result["command_line"]);
	return Status;
}

FZenUpResult ParseZenUpResult(const FCbObject& Result)
{
	FZenUpResult Up;
	Up.Outcome	  = ZenResultString(Result["outcome"]);
	Up.bSponsored = Result["sponsored"].AsBool();
	Up.bRetryable = Result["retryable"].AsBool();
	Up.Pid		  = Result["pid"].AsUInt32();
	Up.Port		  = uint16(Result["port"].AsUInt32());
	Up.SessionId  = Result["session_id"].AsObjectId();

	if (FCbFieldView DataField = Result["data"])
	{
		Up.bHasDataPath = true;
		Up.DataPath		= ZenResultString(DataField);
	}
	Up.ExitReason	= ZenResultString(Result["exit_reason"]);
	Up.Service		= ParseZenServiceStatusResult(Result["service"].AsObjectView());
	Up.ServiceError = ZenResultString(Result["service_error"]);
	Up.bServiceStarted = Result["service_started"].AsBool();
	return Up;
}

// FParse::Token treats a quoted empty argument as end-of-input; equality must preserve it.
static bool ReadServiceCommandLineArgument(const TCHAR*& Cursor, FString& OutArgument)
{
	while (FChar::IsWhitespace(*Cursor))
	{
		++Cursor;
	}
	if (*Cursor == TEXT('\0'))
	{
		OutArgument.Reset();
		return false;
	}
	FParse::Token(Cursor, OutArgument, false);
	return true;
}

// zen registers "--option=value" as "--option value", so the two spellings must tokenize alike.
static TArray<FString> TokenizeServiceCommandLine(const FString& CommandLine)
{
	TArray<FString> Arguments;
	const TCHAR*	Cursor = *CommandLine;
	FString			Argument;
	while (ReadServiceCommandLineArgument(Cursor, Argument))
	{
		int32 EqualsIndex = INDEX_NONE;
		if (Argument.StartsWith(TEXT("--"), ESearchCase::CaseSensitive) && Argument.FindChar(TEXT('='), EqualsIndex) && EqualsIndex > 2)
		{
			Arguments.Add(Argument.Left(EqualsIndex));
			// FParse::Token keeps the quotes of --option="a b"; drop them to match --option "a b".
			FString Value = Argument.RightChop(EqualsIndex + 1);
			if (Value.Len() >= 2 && Value[0] == TEXT('"') && Value[Value.Len() - 1] == TEXT('"'))
			{
				Value.MidInline(1, Value.Len() - 2, EAllowShrinking::No);
			}
			Arguments.Add(MoveTemp(Value));
		}
		else
		{
			Arguments.Add(MoveTemp(Argument));
		}
	}
	return Arguments;
}

// zen rebuilds registration text from parsed arguments; compare tokens to ignore quoting/spacing differences.
bool IsSameServiceCommandLine(const FString& RunningCommandLine, const FString& DesiredCommandLine)
{
	const TArray<FString> RunningArguments = TokenizeServiceCommandLine(RunningCommandLine);
	const TArray<FString> DesiredArguments = TokenizeServiceCommandLine(DesiredCommandLine);
	if (RunningArguments.Num() != DesiredArguments.Num())
	{
		return false;
	}
	for (int32 Index = 0; Index < RunningArguments.Num(); ++Index)
	{
		if (!RunningArguments[Index].Equals(DesiredArguments[Index], ESearchCase::CaseSensitive))
		{
			return false;
		}
	}
	return true;
}

}
