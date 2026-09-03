// Copyright Epic Games, Inc. All Rights Reserved.

#include "Commands/ASDToolCommands.h"   

#include "Compile/CompilerContext.h"    
#include "Setup/ASDCompileJobList.h"  
#include "ASDFiles/SODBFile.h"          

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
// compilepso exists to attach a debugger to a single PSO (or a .fail batch) and see why it fails.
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
	UE_LOGF(LogASDTool, Display, "    -FailFile=<path>          Compile every entry listed in a .fail file");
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
		if (Str.IsEmpty()) { return false; }
		for (TCHAR Ch : Str) { if (!FChar::IsDigit(Ch)) { return false; } }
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
	const bool bHavePSOIndex = (OutArgs.PSOIndex != INDEX_NONE);
	const bool bHaveFailFile = !OutArgs.FailFile.IsEmpty();
	if (bHavePSOIndex && bHaveFailFile)
	{
		UE_LOGF(LogASDTool, Error, "compilepso: -PSOIndex and -FailFile are mutually exclusive.");
		PrintCompilePSOUsage();
		return false;
	}
	return true;
}

/** Parse fail-file indices. Optional trailing fields, such as reason=, are ignored. */
static bool ParseFailFile(const FString& Path, TArray<int32>& OutIndices)
{
	FString Contents;
	if (!FFileHelper::LoadFileToString(Contents, *Path))
	{
		UE_LOGF(LogASDTool, Error, "Failed to read fail file: %ls", *Path);
		return false;
	}

	TArray<FString> Lines;
	Contents.ParseIntoArrayLines(Lines);
	for (const FString& Line : Lines)
	{
		const FString Trimmed = Line.TrimStartAndEnd();
		if (Trimmed.IsEmpty() || Trimmed.StartsWith(TEXT("#")))
		{
			continue;
		}
		const int32 Eq = Trimmed.Find(TEXT("index="));
		if (Eq == INDEX_NONE)
		{
			UE_LOGF(LogASDTool, Warning, "Skipping unparseable fail-file line: '%ls'", *Trimmed);
			continue;
		}
		constexpr int32 IndexPrefixLen = 6; // len("index=")
		FString Tail  = Trimmed.RightChop(Eq + IndexPrefixLen);
		const int32 Sp = Tail.Find(TEXT(" "));
		if (Sp != INDEX_NONE)
		{
			Tail = Tail.Left(Sp);
		}
		if (Tail.IsEmpty())
		{
			UE_LOGF(LogASDTool, Warning, "Skipping fail-file line with an empty index: '%ls'", *Trimmed);
			continue;
		}
		bool bValidIndex = true;
		for (TCHAR Character : Tail)
		{
			if (Character < TEXT('0') || Character > TEXT('9'))
			{
				bValidIndex = false;
				break;
			}
		}
		if (!bValidIndex)
		{
			UE_LOGF(LogASDTool, Warning, "Skipping fail-file line with an invalid index: '%ls'", *Trimmed);
			continue;
		}
		OutIndices.Add(FCString::Atoi(*Tail));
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
		if (!ParseFailFile(Args.FailFile, Indices) || Indices.IsEmpty())
		{
			UE_LOGF(LogASDTool, Error, "Fail file empty or unreadable: %ls", *Args.FailFile);
			return 1;
		}
		UE_LOGF(LogASDTool, Display, "compilepso: %d entries from %ls", Indices.Num(), *Args.FailFile);
	}
	else
	{
		Indices.Reserve(SODBEntries.Num());
		for (int32 i = 0; i < SODBEntries.Num(); ++i) { Indices.Add(i); }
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
	const FString TempDir = FPaths::GetPath(Job.OutputPath)
		/ FString::Printf(TEXT(".compilepso_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
	const FString TempPSDB = TempDir / TEXT("repro.psdb");
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*TempDir, /*RequireExists=*/false, /*Tree=*/true); };

	FArrayItemSource Source(SODBEntries, Indices);
	FString CompileError;
	FCompileLoopStats Stats = RunCompileLoop(Source, Job, AppDesc, TempPSDB,
		[](int32 SourceIndex, HRESULT Hr, ECompileOutcome Outcome)
		{
			UE_LOGF(LogASDTool, Display,
				"  PSO %d: CompilePipelineState -> HRESULT 0x%08X (%ls, reason=%ls)",
				SourceIndex, (int32)Hr, SUCCEEDED(Hr) ? TEXT("OK") : TEXT("FAILED"), CompileOutcomeToString(Outcome));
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
	return (Stats.NumSkippedUnsupported == 0 && Stats.NumFatal() == 0) ? 0 : 1;
}

} // namespace ASDTool
