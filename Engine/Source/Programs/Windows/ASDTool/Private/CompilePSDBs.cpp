// Copyright Epic Games, Inc. All Rights Reserved.

#include "ASDToolCommands.h"

#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"

#include "SODBFile.h"
#include "SODBSharedRegion.h"
#include "ASDToolUtil.h"
#include "ASDCompression.h"
#include "ASDSqlUtils.h"
#include "ASDD3D12Utils.h"
#include "ASDCompileJobList.h"

#include "HAL/PlatformProcess.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeExit.h"

namespace ASDTool
{

//--------------------------------------------------------------------------------------------------
// Command-line arguments
//--------------------------------------------------------------------------------------------------

// Dispatcher command-line args.
struct FCompilePSDBsArgs
{
	FString JobListFile;
	int32   JobIndex        = INDEX_NONE;
	bool    bUseCompilerExe = false;       // Compile via D3D12StateObjectCompiler.exe instead of spawning workers
	bool    bNoCompress     = false;       // Skip Kraken compression of the output PSDB (local debug only)
	int32   NumWorkers      = 0;           // 0 = auto (all hardware cores)
};

//--------------------------------------------------------------------------------------------------
// Exe compilation
//--------------------------------------------------------------------------------------------------

/** Compile the job via D3D12StateObjectCompiler.exe. */
static bool CompileWithExe(
	const ASDCore::FASDCompileJobCommon& Common,
	const ASDCore::FASDCompileJobItem&   Job)
{
	UE_LOGF(LogASDTool, Display, "=== Compiling PSDB (EXE): %ls | ABI %llu | %ls ===",
		*Job.AdapterFamily, Job.ABI, *Job.SODBName);

	const FString CompilerExe = FindAgilitySDKFile(TEXT("D3D12StateObjectCompiler.exe"));
	if (CompilerExe.IsEmpty())
	{
		UE_LOGF(LogASDTool, Error, "D3D12StateObjectCompiler.exe not found in the AgilitySDK drop.");
		return false;
	}

	IFileManager::Get().MakeDirectory(*FPaths::GetPath(Job.OutputPath), true);

	// D3D12StateObjectCompiler.exe reads SQLite directly and can't consume our compressed header.
	// Decompress on disk; idempotent (no-op when already uncompressed) so subsequent runs are free.
	if (!ASDCore::DecompressFileInPlace(Job.SODBPath, ASDCore::SODBCompressedMagic))
	{
		UE_LOGF(LogASDTool, Error, "Failed to decompress SODB in place for EXE compile: %ls", *Job.SODBPath);
		return false;
	}

	const FString Args = FString::Printf(
		TEXT("compile \"%s\" \"%s\" --plugin \"%s\" --adapter-family \"%s\" --abi %llu --name \"%s\" --exe-filename \"%s\" --engine \"%s\""),
		*Job.SODBPath, *Job.OutputPath, *Job.PluginDLL,
		*Job.AdapterFamily, Job.ABI, *Common.AppName, *Common.ExeFilename, *Common.EngineName);

	FString Output;
	const int32 ExitCode = RunProcess(CompilerExe, Args, Output, true);
	if (ExitCode != 0)
	{
		UE_LOGF(LogASDTool, Error, "  FAILED [%ls, ABI %llu, %ls] exit code %d",
			*Job.AdapterFamily, Job.ABI, *Job.SODBName, ExitCode);
		return false;
	}
	return true;
}



/** Per-worker bookkeeping owned by CompileWithProcesses. No threads, no IPC handles --
 *  workers communicate with the coordinator entirely through the shared SODB region. */
struct FWorkerHandler
{
	int32       WorkerIndex = INDEX_NONE;
	FString     OutputPath;     // Where this worker writes its per-process PSDB
	FProcHandle Process;
};

/** Coordinator-side: publish SODB raw materials + an atomic work queue in named shared memory,
 *  spawn N child processes that consume from the queue, wait for them to exit, merge the
 *  per-worker PSDBs into a single Job.OutputPath. */
static bool CompileWithProcesses(
	const FCompilePSDBsArgs& Args,
	const ASDCore::FASDCompileJobCommon& Common,
	const ASDCore::FASDCompileJobItem& Job)
{
	UE_LOGF(LogASDTool, Display, "=== Compiling PSDB (Processes): %ls | ABI %llu | %ls ===",
		*Job.AdapterFamily, Job.ABI, *Job.SODBName);

	TArray<FSODBEntry> SODBEntries;
	if (!ReadSODBEntries(Job.SODBPath, SODBEntries))
	{
		UE_LOGF(LogASDTool, Error, "Failed to read SODB entries from: %ls", *Job.SODBPath);
		return false;
	}
	if (SODBEntries.IsEmpty())
	{
		UE_LOGF(LogASDTool, Error, "  No SODB entries available for: %ls", *Job.SODBName);
		return false;
	}

	IFileManager::Get().MakeDirectory(*FPaths::GetPath(Job.OutputPath), true);

	const int32 NumWorkers = (Args.NumWorkers > 0) ? Args.NumWorkers : FPlatformMisc::NumberOfCoresIncludingHyperthreads();
	const FString SODBName    = FPaths::GetBaseFilename(Job.OutputPath);
	const FString TempBaseDir = FPaths::GetPath(Job.OutputPath) / TEXT(".tmp");

	if (IFileManager::Get().DirectoryExists(*TempBaseDir))
	{
		IFileManager::Get().DeleteDirectory(*TempBaseDir, false, true);
	}
	IFileManager::Get().MakeDirectory(*TempBaseDir, true);

	// Clean up TempBaseDir on every return path EXCEPT the merge-failure path, which
	// intentionally preserves per-worker PSDBs as a diagnostic aid.
	bool bPreserveTempDir = false;
	ON_SCOPE_EXIT { if (!bPreserveTempDir) { IFileManager::Get().DeleteDirectory(*TempBaseDir, false, true); } };

	UE_LOGF(LogASDTool, Display, "  Compiling %d PSOs across %d worker processes (per-process heap isolation)...",
		SODBEntries.Num(), NumWorkers);

	// Locate the current ASDTool executable to spawn ourselves.
	const FString ExePath = FPlatformProcess::ExecutablePath();
	if (ExePath.IsEmpty())
	{
		UE_LOGF(LogASDTool, Error, "Could not locate own executable path for worker spawn.");
		return false;
	}

	const int32 TotalPSOs = SODBEntries.Num();

	// Publish SODB raw materials + atomic counters into a named shared region; kept mapped
	// in the coordinator until all workers exit (Win32 refcounts the section).
	const double SerializeStart = FPlatformTime::Seconds();
	const uint64 SharedSODBSize = FSODBSharedRegionWriter::ComputeRequiredSize(SODBEntries);
	// MapNamedSharedMemoryRegion only skips the Global\ namespace (avoids needing
	// SeCreateGlobalPrivilege) when the name is EGuidFormats::DigitsWithHyphensInBraces.
	const FString SharedSODBName = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensInBraces);

	FPlatformMemory::FSharedMemoryRegion* SharedSODBRegion = FPlatformMemory::MapNamedSharedMemoryRegion(
		SharedSODBName,
		/*bCreate=*/true,
		FPlatformMemory::ESharedMemoryAccess::Read | FPlatformMemory::ESharedMemoryAccess::Write,
		(SIZE_T)SharedSODBSize);
	if (!SharedSODBRegion)
	{
		UE_LOGF(LogASDTool, Error, "Failed to map named shared memory region '%ls' (%llu bytes).",
			*SharedSODBName, (unsigned long long)SharedSODBSize);
		return false;
	}

	auto UnmapShared = [&]()
	{
		if (SharedSODBRegion)
		{
			FPlatformMemory::UnmapNamedSharedMemoryRegion(SharedSODBRegion);
			SharedSODBRegion = nullptr;
		}
	};

	if (!FSODBSharedRegionWriter::Serialize(SODBEntries, SharedSODBRegion->GetAddress(), SharedSODBRegion->GetSize()))
	{
		UE_LOGF(LogASDTool, Error, "FSODBSharedRegionWriter::Serialize failed.");
		UnmapShared();
		return false;
	}

	// Coordinator no longer needs the in-process FSODBEntry copies -- workers read straight
	// out of shared memory.
	SODBEntries.Empty();

	// Bind a view to the same region so the coordinator can poll progress counters.
	FSODBSharedView CoordView;
	if (!CoordView.Open(SharedSODBRegion->GetAddress(), SharedSODBRegion->GetSize()))
	{
		UE_LOGF(LogASDTool, Error, "Coordinator failed to open shared SODB view.");
		UnmapShared();
		return false;
	}

	const double SerializeSeconds = FPlatformTime::Seconds() - SerializeStart;
	UE_LOGF(LogASDTool, Display,
		"  Shared SODB: published %.1f MB to '%ls' in %.2f s",
		(double)SharedSODBSize / (1024.0 * 1024.0), *SharedSODBName, SerializeSeconds);

	TArray<TUniquePtr<FWorkerHandler>> Handlers;
	Handlers.Reserve(NumWorkers);

	// Forcibly terminate + reap any workers we have already spawned. Used by error paths in the
	// spawn loop -- without this, a partial-spawn failure leaves the already-running workers
	// orphaned: they keep claiming PSO indices and writing per-worker PSDBs that nobody will
	// merge, burning CPU for minutes after the dispatcher has already returned failure.
	auto TerminateAllWorkers = [&Handlers]()
	{
		for (TUniquePtr<FWorkerHandler>& H : Handlers)
		{
			if (H->Process.IsValid())
			{
				FPlatformProcess::TerminateProc(H->Process, /*KillTree=*/false);
				FPlatformProcess::WaitForProc(H->Process);
				FPlatformProcess::CloseProc(H->Process);
			}
		}
		Handlers.Reset();
	};

	const double SpawnStartTime = FPlatformTime::Seconds();

	// Phase 1: spawn worker processes. Each worker maps the same shared region and
	// fetch_add()s from the shared NextIndex counter to claim work.
	for (int32 i = 0; i < NumWorkers; ++i)
	{
		TUniquePtr<FWorkerHandler> H = MakeUnique<FWorkerHandler>();
		H->WorkerIndex = i;
		H->OutputPath  = TempBaseDir / FString::Printf(TEXT("worker_%d.psdb"), i);

		const FString WorkerArgs = FString::Printf(
			TEXT("compilepsdbworker -JobListFile=\"%s\" -JobIndex=%d")
			TEXT(" -WorkerOutput=\"%s\" -SharedSODBName=\"%s\" -SharedSODBSize=%llu"),
			*Args.JobListFile, Args.JobIndex,
			*H->OutputPath, *SharedSODBName, (unsigned long long)SharedSODBSize);

		uint32 ChildProcessId = 0;
		H->Process = FPlatformProcess::CreateProc(
			*ExePath,
			*WorkerArgs,
			/*bLaunchDetached=*/false,
			/*bLaunchHidden=*/true,
			/*bLaunchReallyHidden=*/true,
			&ChildProcessId,
			/*PriorityModifier=*/0,
			/*OptionalWorkingDirectory=*/nullptr,
			/*PipeWriteChild=*/nullptr,
			/*PipeReadChild=*/nullptr);

		if (!H->Process.IsValid())
		{
			UE_LOGF(LogASDTool, Error, "Failed to spawn worker %d; terminating %d already-spawned workers.",
				i, Handlers.Num());
			TerminateAllWorkers();
			UnmapShared();
			return false;
		}

		Handlers.Add(MoveTemp(H));
	}

	const double SpawnSeconds = FPlatformTime::Seconds() - SpawnStartTime;
	UE_LOGF(LogASDTool, Display, "  Spawned %d workers in %.2f s", NumWorkers, SpawnSeconds);

	// Phase 2: poll progress while workers run; the coordinator is otherwise idle here.
	const double DispatchStartTime = FPlatformTime::Seconds();
	constexpr double DispatchTimeoutSeconds = 30.0 * 60.0;  // 30 min hard cap; abort hung workers
	uint32 LastProgress = 0;
	for (;;)
	{
		bool bAnyAlive = false;
		for (const TUniquePtr<FWorkerHandler>& H : Handlers)
		{
			if (H->Process.IsValid() && FPlatformProcess::IsProcRunning(H->Process))
			{
				bAnyAlive = true;
				break;
			}
		}

		const uint32 NumCompiledNow = CoordView.GetCompiledCount();
		// Round down to a 500-PSO milestone so we don't double-log the same boundary.
		const uint32 ProgressMilestone = (NumCompiledNow / 500) * 500;
		if (ProgressMilestone > LastProgress && ProgressMilestone > 0)
		{
			UE_LOGF(LogASDTool, Display, "    Progress: %u / %d compiled", ProgressMilestone, TotalPSOs);
			LastProgress = ProgressMilestone;
		}

		if (FPlatformTime::Seconds() - DispatchStartTime > DispatchTimeoutSeconds)
		{
			UE_LOGF(LogASDTool, Error,
				"Compile dispatch exceeded %.0f s (%u / %d compiled, %u failed); terminating workers.",
				DispatchTimeoutSeconds, NumCompiledNow, TotalPSOs, CoordView.GetFailedCount());
			TerminateAllWorkers();
			UnmapShared();
			return false;
		}

		if (!bAnyAlive)
		{
			break;
		}
		FPlatformProcess::Sleep(0.25f);
	}

	// Phase 3: harvest exit codes + close handles. Anything non-zero gets surfaced; we also
	// scan for <output>.err sentinel files written by workers that hit fatal setup errors.
	int32 NumWorkersExited      = 0;
	int32 NumWorkersFailedExit  = 0;
	for (TUniquePtr<FWorkerHandler>& H : Handlers)
	{
		if (!H->Process.IsValid())
		{
			continue;
		}
		FPlatformProcess::WaitForProc(H->Process);
		int32 ExitCode = 0;
		FPlatformProcess::GetProcReturnCode(H->Process, &ExitCode);
		FPlatformProcess::CloseProc(H->Process);
		++NumWorkersExited;
		if (ExitCode != 0)
		{
			++NumWorkersFailedExit;
			const FString ErrPath = H->OutputPath + TEXT(".err");
			FString ErrMsg;
			if (FFileHelper::LoadFileToString(ErrMsg, *ErrPath))
			{
				UE_LOGF(LogASDTool, Warning, "  Worker %d exited with code %d: %ls",
					H->WorkerIndex, ExitCode, *ErrMsg);
			}
			else
			{
				UE_LOGF(LogASDTool, Warning, "  Worker %d exited with code %d (no .err file)",
					H->WorkerIndex, ExitCode);
			}
		}
	}

	const double DispatchSeconds = FPlatformTime::Seconds() - DispatchStartTime;
	const int32  NumCompiled  = (int32)CoordView.GetCompiledCount();
	const int32  NumFailed    = (int32)CoordView.GetFailedCount();
	const int32  NumProcessed = NumCompiled + NumFailed;

	// Aggregate throughput across all worker processes for the dispatch phase. Coarse
	// "effective" per-PSO number rather than the actual CompilePipelineState cost.
	const double PSOsPerSecond  = (DispatchSeconds > 0.0) ? (double)NumProcessed / DispatchSeconds : 0.0;
	const double PerWorkerAvgMs = (NumProcessed > 0)
		? (DispatchSeconds * 1000.0 * (double)NumWorkers) / (double)NumProcessed
		: 0.0;

	UE_LOGF(LogASDTool, Display,
		"  Process compile done: %d compiled, %d failed (%d processed) in %.1f s | %d workers | %.1f PSO/s | %.1f ms/PSO/worker",
		NumCompiled, NumFailed, NumProcessed, DispatchSeconds, NumWorkers, PSOsPerSecond, PerWorkerAvgMs);
	if (NumWorkersFailedExit > 0)
	{
		UE_LOGF(LogASDTool, Warning, "  %d / %d workers exited non-zero", NumWorkersFailedExit, NumWorkersExited);
	}

	// Surface ghost PSOs: indices that were claimed via NextIndex.fetch_add but never
	// reached IncrementCompiled or IncrementFailed -- typically because the worker that
	// claimed them was killed mid-compile (segfault inside the IHV plugin, OOM, etc.).
	// NumProcessed < TotalPSOs means real work was lost; the .fail file won't show these.
	const int32 NumMissing = TotalPSOs - NumProcessed;
	if (NumMissing > 0)
	{
		UE_LOGF(LogASDTool, Warning,
			"  %d PSO(s) claimed by a worker but never reported back -- likely a worker crashed mid-compile",
			NumMissing);
	}

	// PSO indices are stable across runs (SODB read order is deterministic), so the .fail
	// file can be fed straight into `compilepso -FailFile=...` for an in-debugger repro.
	if (NumFailed > 0)
	{
		TArray<FSODBSharedFailureRecord> FailureRecords;
		const uint32 NumRecorded = CoordView.GetFailureRecords(FailureRecords);
		const bool   bOverflow   = ((uint32)NumFailed > NumRecorded);

		// Write the .fail file (one line per record). Bounded -- if the worker queue had more
		// failures than the in-memory cap, an overflow note is appended at the end.
		const FString FailPath = Job.OutputPath + TEXT(".fail");
		FString FailContent;
		FailContent.Reserve(NumRecorded * 48);
		for (const FSODBSharedFailureRecord& R : FailureRecords)
		{
			FailContent += FString::Printf(TEXT("index=%u hresult=0x%08X\n"), R.PSOIndex, R.HResult);
		}
		if (bOverflow)
		{
			FailContent += FString::Printf(
				TEXT("# %d additional failures beyond the in-memory cap of %u were dropped from this list (real total: %d)\n"),
				NumFailed - (int32)NumRecorded, (uint32)SODB_MAX_FAILURE_RECORDS, NumFailed);
		}
		FFileHelper::SaveStringToFile(FailContent, *FailPath);

		// Surface the first few in the log -- enough to spot a pattern, bounded so we don't
		// drown the dispatcher's output on a catastrophic run.
		constexpr int32 LogPreviewMax = 16;
		const int32 PreviewCount = FMath::Min((int32)NumRecorded, LogPreviewMax);
		UE_LOGF(LogASDTool, Warning, "  %d PSO compile failures (full list: %ls)", NumFailed, *FailPath);
		for (int32 i = 0; i < PreviewCount; ++i)
		{
			UE_LOGF(LogASDTool, Warning, "    PSO %u: HRESULT 0x%08X",
				FailureRecords[i].PSOIndex, FailureRecords[i].HResult);
		}
		if ((int32)NumRecorded > PreviewCount)
		{
			UE_LOGF(LogASDTool, Warning, "    ... %d more in %ls",
				(int32)NumRecorded - PreviewCount, *FailPath);
		}
		if (bOverflow)
		{
			UE_LOGF(LogASDTool, Warning,
				"    %d additional failures beyond the in-memory cap of %u were not recorded individually (cap by SODB_MAX_FAILURE_RECORDS).",
				NumFailed - (int32)NumRecorded, (uint32)SODB_MAX_FAILURE_RECORDS);
		}
	}

	// Merge per-worker PSDBs.
	TArray<FString> ExistingPSDBPaths;
	for (const TUniquePtr<FWorkerHandler>& H : Handlers)
	{
		if (FPaths::FileExists(H->OutputPath))
		{
			ExistingPSDBPaths.Add(H->OutputPath);
		}
	}

	double MergeSeconds = 0.0;
	const bool bMergeSuccess = MergePSDBs(ExistingPSDBPaths, Job.OutputPath, MergeSeconds);

	if (!bMergeSuccess)
	{
		UE_LOGF(LogASDTool, Warning, "  Merge failed -- per-worker PSDBs preserved in: %ls", *TempBaseDir);
		bPreserveTempDir = true;
	}

	UnmapShared();
	return bMergeSuccess && NumCompiled > 0;
}


//--------------------------------------------------------------------------------------------------
// Usage / arg parsing (dispatcher)
//--------------------------------------------------------------------------------------------------

static void PrintCompilePSDBsUsage()
{
	UE_LOGF(LogASDTool, Display, "compilepsdbs: compile a single job from a compile job list into a .psdb");
	UE_LOGF(LogASDTool, Display, "");
	UE_LOGF(LogASDTool, Display, "Use setupcompilejobs to produce the job list first.");
	UE_LOGF(LogASDTool, Display, "");
	UE_LOGF(LogASDTool, Display, "Required flags:");
	UE_LOGF(LogASDTool, Display, "    -JobListFile=<path>       Path to the job list JSON produced by setupcompilejobs");
	UE_LOGF(LogASDTool, Display, "    -JobIndex=<n>             Index of the job to run");
	UE_LOGF(LogASDTool, Display, "");
	UE_LOGF(LogASDTool, Display, "Optional flags:");
	UE_LOGF(LogASDTool, Display, "    -UseCompilerExe           Compile via D3D12StateObjectCompiler.exe (single-threaded, slow; debug fallback)");
	UE_LOGF(LogASDTool, Display, "    -NoCompress               Do not compress the output PSDB (compression is on by default)");
	UE_LOGF(LogASDTool, Display, "    -Workers=<n>              Number of worker processes (default: all hardware cores including hyperthreads)");
	UE_LOGF(LogASDTool, Display, "    -Help                     Print this help message");
}

static bool ParseCompilePSDBsArgs(FCompilePSDBsArgs& OutArgs)
{
	const TCHAR* CmdLine = FCommandLine::Get();

	FParse::Value(CmdLine, TEXT("-JobListFile="), OutArgs.JobListFile);

	FString JobIndexStr;
	if (FParse::Value(CmdLine, TEXT("-JobIndex="), JobIndexStr))
	{
		OutArgs.JobIndex = FCString::Atoi(*JobIndexStr);
	}

	if (OutArgs.JobListFile.IsEmpty() || OutArgs.JobIndex == INDEX_NONE)
	{
		UE_LOGF(LogASDTool, Error, "compilepsdbs requires -JobListFile=<path> and -JobIndex=<N>. Run setupcompilejobs first.");
		PrintCompilePSDBsUsage();
		return false;
	}

	OutArgs.bUseCompilerExe = FParse::Param(CmdLine, TEXT("UseCompilerExe"));
	OutArgs.bNoCompress     = FParse::Param(CmdLine, TEXT("NoCompress"));

	FString WorkersStr;
	if (FParse::Value(CmdLine, TEXT("-Workers="), WorkersStr))
	{
		OutArgs.NumWorkers = FCString::Atoi(*WorkersStr);
	}
	else if (FParse::Value(CmdLine, TEXT("-Threads="), WorkersStr))
	{
		// Deprecated alias from the threaded-COM era. Some build scripts and cron jobs may
		// still pass -Threads=N; honor it with a warning so they keep working until updated.
		OutArgs.NumWorkers = FCString::Atoi(*WorkersStr);
		UE_LOGF(LogASDTool, Warning,
			"-Threads=%d is deprecated; use -Workers=%d instead. The flag is honored for now but will be removed.",
			OutArgs.NumWorkers, OutArgs.NumWorkers);
	}

	return true;
}


//--------------------------------------------------------------------------------------------------
// compilepsdbs -- dispatcher entry point. Reads the job list, dispatches one entry through
// the EXE or process-pool path, optionally compresses the output.
//--------------------------------------------------------------------------------------------------

int32 CompilePSDBs()
{
	const TCHAR* CmdLine = FCommandLine::Get();

	if (FParse::Param(CmdLine, TEXT("h")) || FParse::Param(CmdLine, TEXT("help")))
	{
		PrintCompilePSDBsUsage();
		return 0;
	}

	const uint64 TotalStartCycles = FPlatformTime::Cycles64();

	// Parse args.
	FCompilePSDBsArgs Args;
	if (!ParseCompilePSDBsArgs(Args))
	{
		return 1;
	}

	// Load the job list and pick the requested entry.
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

	const ASDCore::FASDCompileJobCommon& Common = JobList.Common;
	const ASDCore::FASDCompileJobItem&   Job    = JobList.Jobs[Args.JobIndex];

	UE_LOGF(LogASDTool, Display,
		"compilepsdbs: job %d/%d, %ls ABI=%llu, output=%ls",
		Args.JobIndex, JobList.Jobs.Num(), *Job.AdapterFamily, Job.ABI, *Job.OutputPath);
	const TCHAR* PathLabel = Args.bUseCompilerExe ? TEXT("EXE") : TEXT("Processes (coordinator)");
	UE_LOGF(LogASDTool, Display, "Compile path: %ls", PathLabel);

	// Compile. Both paths produce a single-file PSDB at Job.OutputPath (the coordinator path
	// merges per-worker shards before compression).
	bool bCompileSuccess;
	if (Args.bUseCompilerExe)
	{
		bCompileSuccess = CompileWithExe(Common, Job);
	}
	else
	{
		bCompileSuccess = CompileWithProcesses(Args, Common, Job);
	}

	// Compress the single output file in place. Default is ON; -NoCompress skips it for local
	// debugging.
	const bool bShouldCompress = bCompileSuccess && !Args.bNoCompress;
	bool bCompressSuccess = true;
	if (bShouldCompress)
	{
		const int64 MinChunkSize = (int64)Common.CompressChunkSizeMB << 20;
		bCompressSuccess = ASDCore::CompressFileInPlace(Job.OutputPath, ASDCore::PSDBCompressedMagic, MinChunkSize);
		if (!bCompressSuccess)
		{
			UE_LOGF(LogASDTool, Error, "Compression failed for: %ls", *Job.OutputPath);
		}
	}

	const double ElapsedSeconds = FPlatformTime::ToSeconds64(FPlatformTime::Cycles64() - TotalStartCycles);
	UE_LOGF(LogASDTool, Display, "");
	UE_LOGF(LogASDTool, Display, "=== compilepsdbs Summary ===");
	UE_LOGF(LogASDTool, Display, "  Compile:    %ls", bCompileSuccess  ? TEXT("OK") : TEXT("FAILED"));
	if (bShouldCompress)
	{
		UE_LOGF(LogASDTool, Display, "  Compress:   %ls", bCompressSuccess ? TEXT("OK") : TEXT("FAILED"));
	}
	UE_LOGF(LogASDTool, Display, "  Total time: %.1f s", ElapsedSeconds);
	UE_LOGF(LogASDTool, Display, "  Output:     %ls", *Job.OutputPath);

	return (bCompileSuccess && bCompressSuccess) ? 0 : 1;
}

}; // namespace ASDTool
