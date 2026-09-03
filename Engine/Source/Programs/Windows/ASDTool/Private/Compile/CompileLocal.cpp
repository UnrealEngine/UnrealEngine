// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompilePipeline.h"
#include "CompilerContext.h"

#include "Commands/ASDToolCommands.h"   
#include "Utils/ASDToolUtil.h"       
#include "SODBSharedRegion.h"  

#include "Setup/ASDCompileJobList.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"   
#include "HAL/PlatformProcess.h"
#include "Misc/FileHelper.h"    
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

namespace ASDTool
{

//--------------------------------------------------------------------------------------------------
// Shared helpers
//--------------------------------------------------------------------------------------------------

/** Per-job-unique transient directory next to the job output. Jobs for different SODBs can share
 *  the same output directory (family/abi), so the temp dir must be unique per dispatch -- a GUID
 *  suffix guarantees concurrent pipelined jobs never delete each other's in-flight temp files. */
static FString MakeTransientDir(const FString& JobOutputPath)
{
	return FPaths::GetPath(JobOutputPath)
		/ FString::Printf(TEXT(".asdcompile_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
}

//--------------------------------------------------------------------------------------------------
// Exe -- out-of-process fallback/debug path.
//--------------------------------------------------------------------------------------------------
static TArray<FPSDBEntry> CompileExe(
	const TArray<FSODBEntry>& SODBEntries,
	TConstArrayView<int32>                      MissIndices,
	const ASDCore::FASDCompileJobItem&          Job,
	const ASDCore::FApplicationDesc&        	AppDesc,
	uint64                                  	ExpectedProfileVersion)
{
	TArray<FPSDBEntry> Compiled;

	const FString CompilerExe = FindAgilitySDKFile(TEXT("D3D12StateObjectCompiler.exe"));
	if (CompilerExe.IsEmpty())
	{
		UE_LOGF(LogASDTool, Error, "  [Compile:Exe] D3D12StateObjectCompiler.exe not found in the AgilitySDK drop.");
		return Compiled;
	}

	const FString TempDir  = MakeTransientDir(Job.OutputPath);
	const FString TempSODB = TempDir / TEXT("misses.sodb");
	const FString TempPSDB = TempDir / TEXT("misses.psdb");
	IFileManager::Get().MakeDirectory(*TempDir, /*Tree=*/true);
	bool bPreserveTempDir = false;
	ON_SCOPE_EXIT
	{
		if (!bPreserveTempDir)
		{
			IFileManager::Get().DeleteDirectory(*TempDir, /*RequireExists=*/false, /*Tree=*/true);
		}
	};

	// Materialize the misses into an SODB the compiler can consume (indexed subset; no copies).
	if (!WriteSODBEntries(TempSODB, SODBEntries, MissIndices))
	{
		UE_LOGF(LogASDTool, Error, "  [Compile:Exe] Failed to write transient SODB: %ls", *TempSODB);
		return Compiled;
	}

	const FString Args = FString::Printf(
		TEXT("compile \"%s\" \"%s\" --plugin \"%s\" --adapter-family \"%s\" --abi %llu --name \"%s\" --exe-filename \"%s\" --app-version %llu --engine \"%s\" --engine-version %llu"),
		*TempSODB, *TempPSDB, *Job.PluginDLL,
		*Job.AdapterFamily, (unsigned long long)Job.ABI,
		*AppDesc.AppName, *AppDesc.ExeFilename, (unsigned long long)AppDesc.AppVersion,
		*AppDesc.EngineName, (unsigned long long)AppDesc.EngineVersion);

	FString Output;
	const int32 ExitCode = RunProcess(CompilerExe, Args, Output, /*bLogOutput=*/true);
	if (ExitCode != 0)
	{
		UE_LOGF(LogASDTool, Error, "  [Compile:Exe] Compile FAILED [%ls, ABI %llu] exit code %d",
			*Job.AdapterFamily, Job.ABI, ExitCode);
		return Compiled;
	}

	// Read the shard PSDB back as PSDB entries (plugin SQLite read path).
	FPSDBMetadata ShardMeta;
	if (!ReadPSDBEntries(TempPSDB, EPSDBBackend::Sql, ShardMeta, Compiled))
	{
		UE_LOGF(LogASDTool, Error, "  [Compile:Exe] Failed to read compiled shard: %ls", *TempPSDB);
		Compiled.Reset();
	}
	else if (ShardMeta.AppProfileVersion != ExpectedProfileVersion)
	{
		ReportProfileVersionMismatch(ShardMeta.AppProfileVersion, ExpectedProfileVersion, TempPSDB);
		bPreserveTempDir = true;
		Compiled.Reset();
	}

	UE_LOGF(LogASDTool, Display, "  [Compile:Exe] Compiled %d PSO(s) for %ls (ABI %llu)",
		Compiled.Num(), *Job.AdapterFamily, Job.ABI);

	return Compiled;
}

//--------------------------------------------------------------------------------------------------
// PerProcess -- local multi-core: spawn compileworker children that each run the in-process compile
// loop over a shared-memory SODB region. Stripped of all DDC logic (the host owns DDC now).
// Job/AppDesc identity is passed to the workers via command-line flags (no temp job-list file).
//--------------------------------------------------------------------------------------------------

namespace PerProcess
{

/** Per-worker bookkeeping. Workers communicate with the coordinator through the shared SODB
 *  region's atomic counters; no IPC handles or named pipes needed. */
struct FWorkerHandler
{
	int32       WorkerIndex = INDEX_NONE;
	FString     OutputPath;     // Where this worker writes its per-process PSDB shard
	FProcHandle Process;
};

struct FHarvestStats
{
	int32 NumExited     = 0;
	int32 NumFailedExit = 0;
};

/** RAII wrapper around the named shared SODB region. Maps on Open(), unmaps in destructor. */
struct FSharedRegion
{
	~FSharedRegion()
	{
		if (Region)
		{
			FPlatformMemory::UnmapNamedSharedMemoryRegion(Region);
			Region = nullptr;
		}
	}

	bool Open(const FString& InName, uint64 InSize)
	{
		Name   = InName;
		Size   = InSize;
		Region = FPlatformMemory::MapNamedSharedMemoryRegion(
			Name,
			/*bCreate=*/true,
			FPlatformMemory::ESharedMemoryAccess::Read | FPlatformMemory::ESharedMemoryAccess::Write,
			(SIZE_T)Size);
		if (!Region)
		{
			UE_LOGF(LogASDTool, Error, "PerProcess: failed to map shared memory '%ls' (%llu bytes).",
				*Name, (unsigned long long)Size);
			return false;
		}
		return true;
	}

	void* GetAddress() const { return Region ? Region->GetAddress() : nullptr; }

	FString                              Name;
	uint64                               Size   = 0;
	FPlatformMemory::FSharedMemoryRegion* Region = nullptr;
};

/** Forcibly terminate + reap any workers already spawned. Used by the spawn loop's partial-
 *  failure path -- without this, orphaned workers keep claiming PSO indices for minutes. */
static void TerminateAll(TArray<FWorkerHandler>& Handlers)
{
	for (FWorkerHandler& H : Handlers)
	{
		if (H.Process.IsValid())
		{
			FPlatformProcess::TerminateProc(H.Process, /*KillTree=*/false);
			FPlatformProcess::WaitForProc(H.Process);
			FPlatformProcess::CloseProc(H.Process);
		}
	}
	Handlers.Reset();
}

/** Spawn NumWorkers child ASDTool processes, each pointed at the shared SODB region. Job/AppDesc
 *  identity is passed directly via flags (no temp job-list file). */
static bool SpawnWorkers(
	const FString&                     ExePath,
	const ASDCore::FASDCompileJobItem& Job,
	const ASDCore::FApplicationDesc&   AppDesc,
	const FString&        TempBaseDir,
	const FString&        SharedRegionName,
	uint64                SharedRegionSize,
	int32                 NumWorkers,
	TArray<FWorkerHandler>& OutHandlers)
{
	OutHandlers.Reserve(NumWorkers);

	const double SpawnStart = FPlatformTime::Seconds();

	for (int32 i = 0; i < NumWorkers; ++i)
	{
		FWorkerHandler H;
		H.WorkerIndex = i;
		H.OutputPath  = TempBaseDir / FString::Printf(TEXT("worker_%d.psdb"), i);

		// Escape embedded quotes in string args so they don't break argument parsing on the worker.
		auto EscapeArg = [](const FString& Arg) { return Arg.Replace(TEXT("\""), TEXT("\\\"")); };
		const FString WorkerArgs = FString::Printf(
			TEXT("compileworker -OutputPath=\"%s\" -SharedSODBName=\"%s\" -SharedSODBSize=%llu")
			TEXT(" -Plugin=\"%s\" -AdapterFamily=\"%s\" -ABI=%llu -Name=\"%s\" -ExeFilename=\"%s\" -AppVersion=%llu -Engine=\"%s\" -EngineVersion=%llu"),
			*H.OutputPath, *SharedRegionName, (unsigned long long)SharedRegionSize,
			*EscapeArg(Job.PluginDLL), *EscapeArg(Job.AdapterFamily), (unsigned long long)Job.ABI,
			*EscapeArg(AppDesc.AppName), *EscapeArg(AppDesc.ExeFilename), (unsigned long long)AppDesc.AppVersion,
			*EscapeArg(AppDesc.EngineName), (unsigned long long)AppDesc.EngineVersion);

		uint32 ChildPid = 0;
		H.Process = FPlatformProcess::CreateProc(
			*ExePath, *WorkerArgs,
			/*bLaunchDetached=*/false,
			/*bLaunchHidden=*/true,
			/*bLaunchReallyHidden=*/true,
			&ChildPid,
			/*PriorityModifier=*/0,
			/*OptionalWorkingDirectory=*/nullptr,
			/*PipeWriteChild=*/nullptr,
			/*PipeReadChild=*/nullptr);

		if (!H.Process.IsValid())
		{
			UE_LOGF(LogASDTool, Error, "PerProcess: failed to spawn worker %d; terminating %d already-spawned workers.",
				i, OutHandlers.Num());
			TerminateAll(OutHandlers);
			return false;
		}

		OutHandlers.Add(MoveTemp(H));
	}

	UE_LOGF(LogASDTool, Display, "  PerProcess: spawned %d workers in %.2f s",
		NumWorkers, FPlatformTime::Seconds() - SpawnStart);
	return true;
}

/** Poll until every worker has exited (or the hard timeout fires). Returns true on clean drain. */
static bool PollUntilDone(
	TArrayView<FWorkerHandler>       Handlers,
	FSODBSharedView&                 SharedView,
	int32                            TotalPSOs,
	double&                          OutDispatchSeconds)
{
	const double   StartTime  = FPlatformTime::Seconds();
	constexpr double TimeoutSec = 30.0 * 60.0;  // 30 min hard cap
	uint32 LastProgress = 0;

	for (;;)
	{
		bool bAnyAlive = false;
		for (FWorkerHandler& H : Handlers)
		{
			if (H.Process.IsValid() && FPlatformProcess::IsProcRunning(H.Process))
			{
				bAnyAlive = true;
				break;
			}
		}

		const uint32 CompiledNow = SharedView.GetCompiledCount();
		const uint32 SkippedNow  = SharedView.GetSkippedUnsupportedCount();
		const uint32 Milestone   = ((CompiledNow + SkippedNow) / 500) * 500;
		if (Milestone > LastProgress && Milestone > 0)
		{
			UE_LOGF(LogASDTool, Display, "    Progress: %u / %d processed (%u skipped unsupported)",
				Milestone, TotalPSOs, SkippedNow);
			LastProgress = Milestone;
		}

		if (FPlatformTime::Seconds() - StartTime > TimeoutSec)
		{
			UE_LOGF(LogASDTool, Error,
				"PerProcess: compile exceeded %.0f s (%u / %d processed, %u skipped, %u failed); terminating workers.",
				TimeoutSec, CompiledNow + SkippedNow, TotalPSOs,
				SkippedNow, SharedView.GetFailedCount());
			OutDispatchSeconds = FPlatformTime::Seconds() - StartTime;
			return false;
		}

		if (!bAnyAlive)
		{
			break;
		}
		FPlatformProcess::Sleep(0.25f);
	}

	OutDispatchSeconds = FPlatformTime::Seconds() - StartTime;
	return true;
}

/** WaitForProc + GetProcReturnCode on each worker; scrape .err sentinel files. */
static FHarvestStats HarvestExits(TArray<FWorkerHandler>& Handlers)
{
	FHarvestStats Stats;
	for (FWorkerHandler& H : Handlers)
	{
		if (!H.Process.IsValid())
		{
			continue;
		}
		FPlatformProcess::WaitForProc(H.Process);
		int32 ExitCode = 0;
		FPlatformProcess::GetProcReturnCode(H.Process, &ExitCode);
		FPlatformProcess::CloseProc(H.Process);
		++Stats.NumExited;
		if (ExitCode != 0)
		{
			++Stats.NumFailedExit;
			const FString ErrPath = H.OutputPath + TEXT(".err");
			FString ErrMsg;
			if (FFileHelper::LoadFileToString(ErrMsg, *ErrPath))
			{
				UE_LOGF(LogASDTool, Warning, "  PerProcess worker %d exited with code %d: %ls",
					H.WorkerIndex, ExitCode, *ErrMsg);
			}
			else
			{
				UE_LOGF(LogASDTool, Warning, "  PerProcess worker %d exited with code %d (no .err file)",
					H.WorkerIndex, ExitCode);
			}
		}
	}
	return Stats;
}

/** Report throughput + write .fail file for failed compiles. */
static void ReportStats(
	const FString&            JobOutputPath,
	FSODBSharedView&          SharedView,
	const FHarvestStats&      Harvest,
	int32                     TotalPSOs,
	int32                     NumWorkers,
	double                    DispatchSeconds)
{
	const int32 NumCompiled            = (int32)SharedView.GetCompiledCount();
	const int32 NumSkippedUnsupported = (int32)SharedView.GetSkippedUnsupportedCount();
	const int32 NumFailed              = (int32)SharedView.GetFailedCount();
	const int32 NumProcessed           = NumCompiled + NumSkippedUnsupported + NumFailed;

	const double PSOsPerSec  = (DispatchSeconds > 0.0) ? (double)NumProcessed / DispatchSeconds : 0.0;
	const double PerWorkerMs = (NumProcessed > 0 && NumWorkers > 0)
		? (DispatchSeconds * 1000.0 * (double)NumWorkers) / (double)NumProcessed
		: 0.0;

	UE_LOGF(LogASDTool, Display,
		"  PerProcess: %d compiled, %d skipped unsupported, %d failed (%d processed) in %.1f s | %d workers | %.1f PSO/s | %.1f ms/PSO/worker",
		NumCompiled, NumSkippedUnsupported, NumFailed, NumProcessed, DispatchSeconds, NumWorkers, PSOsPerSec, PerWorkerMs);
	if (Harvest.NumFailedExit > 0)
	{
		UE_LOGF(LogASDTool, Warning, "  %d / %d workers exited non-zero", Harvest.NumFailedExit, Harvest.NumExited);
	}

	const int32 NumMissing = TotalPSOs - NumProcessed;
	if (NumMissing > 0)
	{
		UE_LOGF(LogASDTool, Warning,
			"  %d PSO(s) claimed but never reported -- worker likely crashed mid-compile", NumMissing);
	}

	if (NumSkippedUnsupported > 0)
	{
		UE_LOGF(LogASDTool, Display, "  %d PSO(s) skipped as unsupported by the compiler target.", NumSkippedUnsupported);
	}

	// Write .fail file for fatal failures only.
	if (NumFailed > 0)
	{
		TArray<FSODBSharedFailureRecord> FailureRecords;
		const uint32 NumRecorded = SharedView.GetFailureRecords(FailureRecords);

		const FString FailPath = JobOutputPath + TEXT(".fail");
		FString FailContent;
		FailContent.Reserve(NumRecorded * 48);
		for (const FSODBSharedFailureRecord& R : FailureRecords)
		{
			// The shared record buffer contains fatal failures only. Keep the legacy format;
			// compilepso parses the index and ignores any optional trailing fields.
			FailContent += FString::Printf(TEXT("index=%u hresult=0x%08X\n"), R.PSOIndex, R.HResult);
		}
		if ((int32)NumRecorded < NumFailed)
		{
			FailContent += FString::Printf(
				TEXT("# %d additional failures beyond the in-memory cap of %u were dropped\n"),
				NumFailed - (int32)NumRecorded,
				(uint32)SODB_MAX_FAILURE_RECORDS);
		}
		FFileHelper::SaveStringToFile(FailContent, *FailPath);
		UE_LOGF(LogASDTool, Warning, "  %d fatal PSO compile failure(s) logged in %ls", NumFailed, *FailPath);
	}
}

/** Publish the missed entries into a fresh named shared-memory region and open a coordinator view
 *  over it. OutRegion/OutCoordView are filled on success and must outlive the spawned workers. */
static bool PublishSharedRegion(
	const TArray<FSODBEntry>& SODBEntries,
	TConstArrayView<int32>    MissIndices,
	FSharedRegion&            OutRegion,
	FSODBSharedView&          OutCoordView)
{
	const FString RegionName = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensInBraces);
	const uint64  RegionSize = FSODBSharedRegionWriter::ComputeRequiredSize(SODBEntries, MissIndices);

	if (!OutRegion.Open(RegionName, RegionSize))
	{
		return false;   // Open() already logged
	}
	if (!FSODBSharedRegionWriter::SerializeSubset(SODBEntries, MissIndices,
		OutRegion.GetAddress(), RegionSize))
	{
		UE_LOGF(LogASDTool, Error, "  [Compile:PerProcess] Failed to serialize shared SODB region.");
		return false;
	}
	if (!OutCoordView.Open(OutRegion.GetAddress(), RegionSize))
	{
		UE_LOGF(LogASDTool, Error, "  [Compile:PerProcess] Failed to open coordinator view of shared region.");
		return false;
	}
	return true;
}

/** Read every worker's PSDB shard back into a combined entry list. Shard metadata mismatch is
 *  benign (job metadata is canonical); a shard read failure preserves the temp dir for inspection. */
static TArray<FPSDBEntry> HarvestShards(
	const TArray<FWorkerHandler>&      Handlers,
	const ASDCore::FASDCompileJobItem& Job,
	const ASDCore::FApplicationDesc&   AppDesc,
	uint64                             ExpectedProfileVersion,
	bool&                              bOutPreserveTempDir)
{
	const FPSDBMetadata ExpectedMeta = FPSDBMetadata
	{
		/*.ExeFilename       =*/ AppDesc.ExeFilename,
		/*.AppName           =*/ AppDesc.AppName,
		/*.EngineName        =*/ AppDesc.EngineName,
		/*.AppVersion        =*/ AppDesc.AppVersion,
		/*.EngineVersion     =*/ AppDesc.EngineVersion,
		/*.AppProfileVersion =*/ ExpectedProfileVersion,
		/*.Abi               =*/ Job.ABI,
		/*.CompilerVersion   =*/ 0,
		/*.Family            =*/ Job.AdapterFamily
	};

	TArray<FPSDBEntry> Compiled;
	for (const FWorkerHandler& H : Handlers)
	{
		if (!FPaths::FileExists(H.OutputPath))
		{
			continue;
		}

		TArray<FPSDBEntry> ShardEntries;
		FPSDBMetadata      ShardMeta;
		if (!ReadPSDBEntries(H.OutputPath, EPSDBBackend::Sql, ShardMeta, ShardEntries))
		{
			UE_LOGF(LogASDTool, Warning, "  [Compile:PerProcess] ReadPSDBEntries failed for shard: %ls", *H.OutputPath);
			bOutPreserveTempDir = true;
			continue;
		}

		if (ShardMeta.AppProfileVersion != ExpectedProfileVersion)
		{
			ReportProfileVersionMismatch(ShardMeta.AppProfileVersion, ExpectedProfileVersion, H.OutputPath);
			continue;
		}

		// AppName, Family, and ABI mismatches remain warning-only because the host metadata is
		// canonical. Profile-version mismatches are fatal and are rejected above.
		if (ShardMeta.AppName != ExpectedMeta.AppName ||
			ShardMeta.Family  != ExpectedMeta.Family ||
			ShardMeta.Abi     != ExpectedMeta.Abi)
		{
			UE_LOGF(LogASDTool, Warning,
				"  PerProcess: shard metadata mismatch in %ls -- using job metadata as canonical",
				*H.OutputPath);
		}

		Compiled.Append(MoveTemp(ShardEntries));
	}
	return Compiled;
}

} // namespace PerProcess

static FCompileDispatchResult CompilePerProcess(
	const TArray<FSODBEntry>& SODBEntries,
	TConstArrayView<int32>                      MissIndices,
	const ASDCore::FASDCompileJobItem&          Job,
	const ASDCore::FApplicationDesc&       	 	AppDesc,
	uint64                                      ExpectedProfileVersion)
{
	FCompileDispatchResult Result;
	using namespace PerProcess;

	const int32 NumWorkers = FPlatformMisc::NumberOfCoresIncludingHyperthreads();
	const int32 TotalPSOs  = MissIndices.Num();

	if (TotalPSOs == 0)
	{
		return Result;
	}

	const FString CompilerDllPath = FindAgilitySDKFile(TEXT("D3D12StateObjectCompiler.dll"));
	if (CompilerDllPath.IsEmpty())
	{
		UE_LOGF(LogASDTool, Error, "  [Compile:PerProcess] D3D12StateObjectCompiler.dll not found.");
		Result.bDispatchFailed = true;
		return Result;
	}

	const FString TempBaseDir = MakeTransientDir(Job.OutputPath);
	IFileManager::Get().MakeDirectory(*TempBaseDir, /*Tree=*/true);
	bool bPreserveTempDir = false;
	ON_SCOPE_EXIT
	{
		if (!bPreserveTempDir)
		{
			IFileManager::Get().DeleteDirectory(*TempBaseDir, /*RequireExists=*/false, /*Tree=*/true);
		}
	};

	// Publish missed entries into a named shared memory region + open a coordinator view (used for
	// polling progress + collecting failures). Both must outlive the workers, so they live here.
	FSharedRegion   SharedRegion;
	FSODBSharedView CoordView;
	if (!PublishSharedRegion(SODBEntries, MissIndices, SharedRegion, CoordView))
	{
		Result.bDispatchFailed = true;
		return Result;
	}

	UE_LOGF(LogASDTool, Display, "=== Compiling %d PSOs (%d workers) per-process for %ls / ABI %llu ===",
		TotalPSOs, NumWorkers, *Job.AdapterFamily, Job.ABI);

	// Spawn workers across the shared region.
	const FString ExePath = FPlatformProcess::ExecutablePath();
	TArray<FWorkerHandler> Handlers;
	if (!SpawnWorkers(ExePath, Job, AppDesc, TempBaseDir,
		SharedRegion.Name, SharedRegion.Size, NumWorkers, Handlers))
	{
		Result.bDispatchFailed = true;
		return Result;
	}

	// Wait for workers to finish.
	double DispatchSeconds = 0.0;
	const bool bTimedOut = !PollUntilDone(Handlers, CoordView, TotalPSOs, DispatchSeconds);
	if (bTimedOut)
	{
		// Kill workers still running, but don't discard everything -- fall through to
		// HarvestExits/HarvestShards to salvage work from workers that completed before
		// the timeout. On a 30-min timeout window that's potentially a lot of compute.
		for (FWorkerHandler& H : Handlers)
		{
			if (H.Process.IsValid() && FPlatformProcess::IsProcRunning(H.Process))
			{
				FPlatformProcess::TerminateProc(H.Process, /*KillTree=*/false);
			}
		}
	}

	const FHarvestStats Harvest = HarvestExits(Handlers);
	if (bTimedOut || Harvest.NumFailedExit > 0)
	{
		// A worker timeout or non-zero exit is fatal even when the harvested shards happen to
		// contain enough entries to avoid the ordinary missing-entry check.
		Result.bDispatchFailed = true;
	}
	Result.NumSkippedUnsupported = (int32)CoordView.GetSkippedUnsupportedCount();
	Result.NumFailed             = (int32)CoordView.GetFailedCount();
	ReportStats(Job.OutputPath, CoordView, Harvest, TotalPSOs, NumWorkers, DispatchSeconds);

	// Read all worker shards back into plugin-type PSDB entries.
	Result.Entries = HarvestShards(Handlers, Job, AppDesc, ExpectedProfileVersion, bPreserveTempDir);

	UE_LOGF(LogASDTool, Display, "  [Compile:PerProcess] %d PSO(s) compiled across %d shard(s)%ls",
		Result.Entries.Num(), Handlers.Num(), bTimedOut ? TEXT(" (partial -- timed out)") : TEXT(""));

	return Result;
}

//--------------------------------------------------------------------------------------------------
// CompileLocal -- compile one job on this machine, picking the backend.
//   InProcess -> spawn N compileworker children over a shared SODB region (the fast local path).
//   Exe       -> shell the external D3D12StateObjectCompiler.exe.
//--------------------------------------------------------------------------------------------------
FCompileDispatchResult CompileLocal(
	const TArray<FSODBEntry>& SODBEntries,
	TConstArrayView<int32>                      MissIndices,
	const ASDCore::FASDCompileJobItem&          Job,
	const ASDCore::FApplicationDesc&       		AppDesc,
	uint64                                      ExpectedProfileVersion,
	ECompileBackend                             Backend)
{
	switch (Backend)
	{
	case ECompileBackend::InProcess:
		return CompilePerProcess(SODBEntries, MissIndices, Job, AppDesc, ExpectedProfileVersion);

	case ECompileBackend::Exe:
	{
		// The external compiler reports no per-PSO outcome breakdown, so both counts stay zero
		// rather than claiming there were no skips or failures.
		FCompileDispatchResult Result;
		Result.Entries = CompileExe(SODBEntries, MissIndices, Job, AppDesc, ExpectedProfileVersion);
		return Result;
	}

	default:
		checkNoEntry();
		FCompileDispatchResult Result;
		Result.bDispatchFailed = true;
		return Result;
	}
}

} // namespace ASDTool
