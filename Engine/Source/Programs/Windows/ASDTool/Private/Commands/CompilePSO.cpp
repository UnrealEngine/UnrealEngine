// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Commands/ASDToolCommands.h"

#include "Compile/CompileProtocol.h"
#include "Compile/CompilerContext.h"
#include "Setup/ASDCompileJobList.h"
#include "ASDFiles/SODBFile.h"
#include "Utils/ASDToolUtil.h"

#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/Guid.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeExit.h"
#include "HAL/FileManager.h"

namespace ASDTool
{

// ================================================================================================
// compilepso -- in-process single-threaded debug repro tool. Reads a job's SODB, compiles a chosen
// set of PSOs in-process (optionally through the D3D12 debug layer), and reports each PSO's HRESULT.
//
// This is NOT a production path -- the pipeline (compilepsdbs) does real compiles via the worker.
// compilepso exists to attach a debugger to a single PSO (or a report batch) and see why it fails.
// The compiled PSDB is written to a throwaway temp file and discarded.
//
// Usage: ASDTool compilepso -JobListFile=<path> -JobIndex=<n> [-PSOIndex=<n>] [-FailFile=<path>] [-Debug]
// ================================================================================================

struct FCompilePSOArgs
{
	FString JobListFile;
	int32   JobIndex   = INDEX_NONE;
	int32   PSOIndex   = INDEX_NONE;
	FString FailFile;
	bool    bDebug     = false;
};

static void PrintCompilePSOUsage()
{
	UE_LOGF(LogASDTool, Display, "compilepso: compile PSO(s) from a job's SODB in-process for debugging");
	UE_LOGF(LogASDTool, Display, "");
	UE_LOGF(LogASDTool, Display, "Required flags:");
	UE_LOGF(LogASDTool, Display, "    -JobListFile=<path>       Job list JSON produced by setupcompilejobs");
	UE_LOGF(LogASDTool, Display, "    -JobIndex=<n>             Index of the job in that list");
	UE_LOGF(LogASDTool, Display, "");
	UE_LOGF(LogASDTool, Display, "Selection (default: compile every entry in the SODB):");
	UE_LOGF(LogASDTool, Display, "    -PSOIndex=<n>             Compile a single entry from the job's SODB");
	UE_LOGF(LogASDTool, Display, "    -FailFile=<path>          Reproduce non-success GroupKeys from a .report.json");
	UE_LOGF(LogASDTool, Display, "");
	UE_LOGF(LogASDTool, Display, "Optional flags:");
	UE_LOGF(LogASDTool, Display, "    -Debug                    Also run FPSODebugCompiler (D3D12 debug layer) on each entry");
	UE_LOGF(LogASDTool, Display, "    -Help                     Print this help message");
}

static bool ParseCompilePSOArgs(FCompilePSOArgs& OutArgs)
{
	const TCHAR* CmdLine = FCommandLine::Get();

	FParse::Value(CmdLine, TEXT("-JobListFile="), OutArgs.JobListFile);
	FParse::Value(CmdLine, TEXT("-FailFile="), OutArgs.FailFile);

	// Validate index strings before Atoi: FCString::Atoi returns 0 on invalid input,
	// which would silently compile index 0 instead of failing on a malformed value.
	auto ParseIndex = [](const FString& Str, int32& OutVal) -> bool
	{
		if (Str.IsEmpty())
		{
			return false;
		}
		for (TCHAR Ch : Str)
		{
			if (!FChar::IsDigit(Ch))
			{
				return false;
			}
		}
		OutVal = FCString::Atoi(*Str);
		return true;
	};

	FString IntStr;
	if (FParse::Value(CmdLine, TEXT("-JobIndex="), IntStr))
	{
		if (!ParseIndex(IntStr, OutArgs.JobIndex))
		{
			UE_LOGF(LogASDTool, Error, "compilepso: -JobIndex='%ls' is not a valid integer", *IntStr);
			return false;
		}
	}
	if (FParse::Value(CmdLine, TEXT("-PSOIndex="), IntStr))
	{
		if (!ParseIndex(IntStr, OutArgs.PSOIndex))
		{
			UE_LOGF(LogASDTool, Error, "compilepso: -PSOIndex='%ls' is not a valid integer", *IntStr);
			return false;
		}
	}

	OutArgs.bDebug = FParse::Param(CmdLine, TEXT("Debug"));

	if (OutArgs.JobListFile.IsEmpty() || OutArgs.JobIndex == INDEX_NONE)
	{
		UE_LOGF(LogASDTool, Error, "compilepso requires -JobListFile=<path> and -JobIndex=<N>.");
		PrintCompilePSOUsage();
		return false;
	}
	if (OutArgs.PSOIndex != INDEX_NONE && !OutArgs.FailFile.IsEmpty())
	{
		UE_LOGF(LogASDTool, Error, "compilepso: -PSOIndex and -FailFile are mutually exclusive.");
		PrintCompilePSOUsage();
		return false;
	}
	return true;
}

/** Resolve non-success report keys against the current SODB. */
static bool ParseFailFile(const FString& Path, const TArray<FSODBEntry>& Entries, TArray<int32>& OutIndices)
{
	FCompileReport Report;
	FString Error;
	if (!ReadCompileReport(Path, Report, Error))
	{
		UE_LOGF(LogASDTool, Error, "Invalid compile report: %ls", *Error);
		return false;
	}

	FCompileRequest Selection;
	Selection.RequestId = Report.RequestId;
	Selection.BatchId = Report.BatchId;
	for (const FCompileOutcomeRecord& Outcome : Report.Outcomes)
	{
		Selection.GroupKeys.Add(Outcome.GroupKey);
	}
	if (!ResolveCompileSelection(Entries, &Selection, OutIndices, Error))
	{
		UE_LOGF(LogASDTool, Error, "Cannot resolve compile report keys: %ls", *Error);
		return false;
	}
	return true;
}


int32 CompilePSO(const ASDCore::FApplicationDesc& AppDesc)
{
	const TCHAR* CmdLine = FCommandLine::Get();
	if (FParse::Param(CmdLine, TEXT("h")) || FParse::Param(CmdLine, TEXT("help")))
	{
		PrintCompilePSOUsage();
		return 0;
	}

	FCompilePSOArgs Args;
	if (!ParseCompilePSOArgs(Args))
	{
		return 1;
	}

	// Resolve the job.
	ASDCore::FASDCompileJobList JobList;
	FString LoadError;
	if (!ASDCore::ReadASDCompileJobList(Args.JobListFile, JobList, LoadError))
	{
		UE_LOGF(LogASDTool, Error, "%ls", *LoadError);
		return 1;
	}
	if (!JobList.Jobs.IsValidIndex(Args.JobIndex))
	{
		UE_LOGF(LogASDTool, Error, "JobIndex %d is out of range (job list has %d entries)",
			Args.JobIndex, JobList.Jobs.Num());
		return 1;
	}
	const ASDCore::FASDCompileJobItem& Job = JobList.Jobs[Args.JobIndex];

	UE_LOGF(LogASDTool, Display,
		"compilepso: job %d/%d, %ls ABI=%llu, plugin=%ls",
		Args.JobIndex, JobList.Jobs.Num(), *Job.AdapterFamily, Job.ABI, *Job.PluginDLL);

	// Read SODB.
	TArray<FSODBEntry> SODBEntries;
	if (!ReadSODBEntries(Job.SODBPath, SODBEntries) || SODBEntries.IsEmpty())
	{
		UE_LOGF(LogASDTool, Error, "Failed to read SODB or no entries: %ls", *Job.SODBPath);
		return 1;
	}

	// Resolve which entry/entries to compile. Default = all entries in the SODB.
	TArray<int32> Indices;
	if (Args.PSOIndex != INDEX_NONE)
	{
		Indices.Add(Args.PSOIndex);
	}
	else if (!Args.FailFile.IsEmpty())
	{
		if (!ParseFailFile(Args.FailFile, SODBEntries, Indices) || Indices.IsEmpty())
		{
			UE_LOGF(LogASDTool, Error, "Compile report is empty or unreadable: %ls", *Args.FailFile);
			return 1;
		}
		UE_LOGF(LogASDTool, Display, "compilepso: %d entries from %ls", Indices.Num(), *Args.FailFile);
	}
	else
	{
		Indices.Reserve(SODBEntries.Num());
		for (int32 Index = 0; Index < SODBEntries.Num(); ++Index)
		{
			Indices.Add(Index);
		}
		UE_LOGF(LogASDTool, Display, "compilepso: compiling all %d SODB entries in-process%ls",
			Indices.Num(), Args.bDebug ? TEXT(" (with D3D12 debug layer)") : TEXT(""));
	}

	// Validate indices up front.
	for (int32 Idx : Indices)
	{
		if (Idx < 0 || Idx >= SODBEntries.Num())
		{
			UE_LOGF(LogASDTool, Error, "PSO index %d out of range (SODB has %d entries)", Idx, SODBEntries.Num());
			return 1;
		}
	}

	// Compile in-process via the kernel, writing to a throwaway temp PSDB we discard. The per-PSO
	// HRESULTs (the whole point of this tool) come through the OnResult callback.
	const FString TempRoot = FPaths::GetPath(Job.OutputPath) / ASDTool::CompileTempDirectoryName;
	const FString TempDir = ASDTool::MakeCompileJobTempDirectory(TempRoot, Job.AdapterFamily, Job.ABI, Args.JobIndex, TEXT("compilepso"));
	IFileManager::Get().MakeDirectory(*TempDir, /*Tree=*/true);
	const FString TempPSDB = TempDir / TEXT("repro.psdb");
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*TempDir, /*RequireExists=*/false, /*Tree=*/true); };

	FArrayItemSource Source(SODBEntries, Indices);
	FString CompileError;
	FCompileLoopStats Stats = RunCompileLoop(Source, Job, AppDesc, TempPSDB,
		[&SODBEntries](int32 SourceIndex, HRESULT Hr, ECompileOutcome Outcome)
		{
			const bool bPartial = SODBEntries.IsValidIndex(SourceIndex) && SODBEntries[SourceIndex].EntryType == ESODBEntryType::Partial;
			UE_LOGF(LogASDTool, Display, "  %ls %d: %ls -> HRESULT 0x%08X (%ls, reason=%ls)",
				bPartial ? TEXT("State object") : TEXT("PSO"),
				SourceIndex,
				bPartial ? TEXT("CompileStateObject") : TEXT("CompilePipelineState"),
				(int32)Hr, SUCCEEDED(Hr) ? TEXT("OK") : TEXT("FAILED"), CompileOutcomeToString(Outcome));
		},
		Args.bDebug, CompileError);

	if (!CompileError.IsEmpty())
	{
		UE_LOGF(LogASDTool, Error, "compilepso: compiler setup failed: %ls", *CompileError);
		return 1;
	}

	UE_LOGF(LogASDTool, Display, "");
	UE_LOGF(LogASDTool, Display, "=== compilepso Summary ===");
	UE_LOGF(LogASDTool, Display, "  Compiled OK:    %d", Stats.NumOk);
	UE_LOGF(LogASDTool, Display, "  Skipped unsupported: %d", Stats.NumSkippedUnsupported);
	UE_LOGF(LogASDTool, Display, "  Malformed input:   %d", Stats.NumMalformed);
	UE_LOGF(LogASDTool, Display, "  Compile failed:    %d", Stats.NumFailed);

	// compilepso is a diagnostic repro command, so every selected non-success result is an error.
	return (Stats.NumSkippedUnsupported == 0 && Stats.NumOmitted() == 0) ? 0 : 1;
}

} // namespace ASDTool
