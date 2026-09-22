// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompilePipeline.h"
#include "CompilerContext.h"
#include "CompileProtocol.h"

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

/** Return the stable per-job temp directory, separated by backend. */
static FString MakeTransientDir(const FCompileOptions& Options, const ASDCore::FASDCompileJobItem& Job, const TCHAR* BackendName)
{
	checkf(!Options.TempRoot.IsEmpty() && Options.JobIndex != INDEX_NONE, TEXT("Compile temp options were not initialized"));
	return ASDTool::MakeCompileJobTempDirectory(Options.TempRoot, Job.AdapterFamily, Job.ABI, Options.JobIndex, BackendName);
}

//--------------------------------------------------------------------------------------------------
// Exe -- out-of-process fallback/debug path.
//--------------------------------------------------------------------------------------------------
static TArray<FPSDBEntry> CompileExe(
	const TArray<FSODBEntry>& SODBEntries,
	TConstArrayView<int32> MissIndices,
	const ASDCore::FASDCompileJobItem& Job,
	const ASDCore::FApplicationDesc& AppDesc,
	const FCompileOptions& Options,
	bool& bOutDispatchFailed)
{
	bOutDispatchFailed = true;
	TArray<FPSDBEntry> Compiled;

	const FString CompilerExe = FindAgilitySDKFile(TEXT("D3D12StateObjectCompiler.exe"));
	if (CompilerExe.IsEmpty())
	{
		UE_LOGF(LogASDTool, Error, "  [Compile:Exe] D3D12StateObjectCompiler.exe not found in the AgilitySDK drop.");
		return Compiled;
	}

	const FString TempDir  = MakeTransientDir(Options, Job, TEXT("exe"));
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

	// The external process has exited; no compiler handles may remain when finalizing.
	FString FinalizeError;
	if (!FinalizeCompiledPSDB(TempPSDB, FinalizeError))
	{
		UE_LOGF(LogASDTool, Error, "  [Compile:Exe] Finalization failed: %ls", *FinalizeError);
		bPreserveTempDir = true;
		return Compiled;
	}

	// Read the finalized standalone shard.
	FPSDBMetadata ShardMeta;
	if (!ReadPSDBEntries(TempPSDB, EPSDBBackend::Sql, ShardMeta, Compiled))
	{
		UE_LOGF(LogASDTool, Error, "  [Compile:Exe] Failed to read compiled shard: %ls", *TempPSDB);
		Compiled.Reset();
	}
	else if (ShardMeta.AppProfileVersion != Options.ExpectedProfileVersion)
	{
		ReportProfileVersionMismatch(ShardMeta.AppProfileVersion, Options.ExpectedProfileVersion, TempPSDB);
		bPreserveTempDir = true;
		Compiled.Reset();
	}
	else
	{
		bOutDispatchFailed = false;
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
	bool bExitedSuccessfully = false;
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

	void* GetAddress() const
	{
		return Region ? Region->GetAddress() : nullptr;
	}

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
	const FString& ExePath,
	const ASDCore::FASDCompileJobItem& Job,
	const ASDCore::FApplicationDesc& AppDesc,
	const FString& TempBaseDir,
	const FString& SharedRegionName,
	uint64 SharedRegionSize,
	int32 NumWorkers,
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
		auto EscapeArg = [](const FString& Arg)
		{
			return Arg.Replace(TEXT("\""), TEXT("\\\""));
		};
		const FString WorkerArgs = FString::Printf(
			TEXT("compileworker -traceautostart=0 -OutputPath=\"%s\" -SharedSODBName=\"%s\" -SharedSODBSize=%llu")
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
	TArrayView<FWorkerHandler> Handlers,
	FSODBSharedView& SharedView,
	int32 TotalPSOs,
	double& OutDispatchSeconds)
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
		int32 ExitCode = -1;
		H.bExitedSuccessfully = FPlatformProcess::GetProcReturnCode(H.Process, &ExitCode) && ExitCode == 0;
		FPlatformProcess::CloseProc(H.Process);
		++Stats.NumExited;
		if (!H.bExitedSuccessfully)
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

/** Publish the missed entries into a fresh named shared-memory region and open a coordinator view
 *  over it. OutRegion/OutCoordView are filled on success and must outlive the spawned workers. */
static bool PublishSharedRegion(
	const TArray<FSODBEntry>& SODBEntries,
	TConstArrayView<int32> MissIndices,
	FSharedRegion& OutRegion,
	FSODBSharedView& OutCoordView)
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

// Only accepted shards prove success membership; valid reports can still preserve failure
// diagnostics after a fatal worker exit. Unknown work is never counted as another PSO failure.
static void HarvestShards(
	const TArray<FWorkerHandler>& Handlers,
	const TArray<FSODBEntry>& SODBEntries, TConstArrayView<int32> MissIndices,
	const ASDCore::FASDCompileJobItem& Job,
	uint64 ExpectedProfileVersion, bool& bOutPreserveTempDir, FCompileDispatchResult& Result)
{
	TArray<FString> ExpectedKeys;
	TSet<FString> Requested;
	for (int32 Index : MissIndices)
	{
		const FString Key = GroupKeyToString(SODBEntries[Index].Key);
		ExpectedKeys.Add(Key);
		Requested.Add(Key);
	}
	TSet<FString> Seen;
	Result.Report.RequestId = Job.OutputPath;
	Result.Report.BatchId = Job.OutputPath;
	Result.Report.NumRequested = MissIndices.Num();
	for (const FWorkerHandler& H : Handlers)
	{
		FString Error;
		FCompileReport WorkerReport;
		if (!ReadCompileReport(H.OutputPath + TEXT(".report.json"), WorkerReport, Error))
		{
			MarkCompileReportFatal(Result.Report, TEXT("local_report"), Error);
			bOutPreserveTempDir = true;
			continue;
		}

		// Shared workers claim an unknown subset. Validate their original accounting while
		// reading, then validate identity and diagnostics against the full dispatch membership.
		FCompileReport MembershipReport = WorkerReport;
		MembershipReport.NumRequested = MissIndices.Num();
		MarkCompileReportFatal(MembershipReport, TEXT("membership"), TEXT("Shared worker subset validation"));
		if (WorkerReport.NumRequested > MissIndices.Num()
			|| !ValidateCompileReportData(MembershipReport, H.OutputPath, H.OutputPath, ExpectedKeys, Error))
		{
			MarkCompileReportFatal(Result.Report, TEXT("local_report"), TEXT("Worker report identity, count, or outcome membership is invalid"));
			bOutPreserveTempDir = true;
			continue;
		}

		TArray<FPSDBEntry> ShardEntries;
		FPSDBMetadata Meta;
		bool bAcceptShard = H.bExitedSuccessfully && !WorkerReport.bFatal;
		if (!bAcceptShard)
		{
			Error = WorkerReport.bFatal ? WorkerReport.FatalStage + TEXT(": ") + WorkerReport.Error
				: TEXT("Worker did not exit successfully");
		}
		if (bAcceptShard && !ReadPSDBEntries(H.OutputPath, EPSDBBackend::Sql, Meta, ShardEntries))
		{
			bAcceptShard = false;
			Error = TEXT("Missing or unreadable worker PSDB");
		}
		if (bAcceptShard && Meta.AppProfileVersion != ExpectedProfileVersion)
		{
			ReportProfileVersionMismatch(Meta.AppProfileVersion, ExpectedProfileVersion, H.OutputPath);
			bAcceptShard = false;
			Error = TEXT("Worker profile version mismatch");
		}
		TArray<FString> OutcomeKeys;
		for (const FCompileOutcomeRecord& Outcome : WorkerReport.Outcomes)
		{
			OutcomeKeys.Add(Outcome.GroupKey);
		}
		TArray<FString> CombinedKeys = OutcomeKeys;
		if (bAcceptShard)
		{
			for (const FPSDBEntry& Entry : ShardEntries)
			{
				CombinedKeys.Add(GroupKeyToString(Entry.GroupKey));
			}
			bAcceptShard = ShardEntries.Num() == WorkerReport.NumSucceeded
				&& ValidateCompileReportData(WorkerReport, H.OutputPath, H.OutputPath, CombinedKeys, Error);
		}
		if (!bAcceptShard)
		{
			MarkCompileReportFatal(Result.Report, TEXT("local_harvest"), Error.IsEmpty() ? TEXT("Worker shard accounting mismatch") : Error);
			bOutPreserveTempDir = true;
			ShardEntries.Reset();
		}
		const TArray<FString>& WorkerKeys = bAcceptShard ? CombinedKeys : OutcomeKeys;
		TSet<FString> WorkerSet;
		bool bMembershipValid = true;
		for (const FString& Key : WorkerKeys)
		{
			if (!Requested.Contains(Key) || Seen.Contains(Key) || WorkerSet.Contains(Key))
			{
				bMembershipValid = false;
			}
			WorkerSet.Add(Key);
		}
		if (!bMembershipValid)
		{
			MarkCompileReportFatal(Result.Report, TEXT("local_membership"), TEXT("Worker returned duplicate or unrequested GroupKey"));
			bOutPreserveTempDir = true;
			continue;
		}
		for (const FString& Key : WorkerKeys)
		{
			Seen.Add(Key);
		}
		Result.Report.NumSucceeded += ShardEntries.Num();
		Result.Report.NumFailed += WorkerReport.NumFailed;
		Result.Report.NumSkippedUnsupported += WorkerReport.NumSkippedUnsupported;
		Result.Report.Outcomes.Append(MoveTemp(WorkerReport.Outcomes));
		Result.Entries.Append(MoveTemp(ShardEntries));
	}
	if (Seen.Num() != ExpectedKeys.Num())
	{
		MarkCompileReportFatal(Result.Report, TEXT("local_harvest"), TEXT("Some requested GroupKeys have no validated worker result"));
	}
	FString Error;
	if (!ValidateCompileReportData(Result.Report, Job.OutputPath, Job.OutputPath, ExpectedKeys, Error))
	{
		MarkCompileReportFatal(Result.Report, TEXT("local_harvest"), Error);
	}
	if (Result.Report.bFatal)
	{
		bOutPreserveTempDir = true;
		Result.Entries.Reset();
	}
}

} // namespace PerProcess

static FCompileDispatchResult CompilePerProcess(
	const TArray<FSODBEntry>& SODBEntries,
	TConstArrayView<int32> MissIndices,
	const ASDCore::FASDCompileJobItem& Job,
	const ASDCore::FApplicationDesc& AppDesc,
	const FCompileOptions& Options)
{
	FCompileDispatchResult Result;
	Result.Report.RequestId = Job.OutputPath;
	Result.Report.BatchId = Job.OutputPath;
	Result.Report.NumRequested = MissIndices.Num();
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
		Result.Report.bFatal = true;
		Result.Report.FatalStage = TEXT("compiler_setup");
		Result.Report.Error = TEXT("Compiler DLL not found");
		return Result;
	}

	const FString TempBaseDir = MakeTransientDir(Options, Job, TEXT("local"));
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
	// polling progress only). Both must outlive the workers, so they live here.
	FSharedRegion   SharedRegion;
	FSODBSharedView CoordView;
	if (!PublishSharedRegion(SODBEntries, MissIndices, SharedRegion, CoordView))
	{
		Result.Report.bFatal = true;
		Result.Report.FatalStage = TEXT("shared_input");
		Result.Report.Error = TEXT("Failed to publish shared SODB");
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
		Result.Report.bFatal = true;
		Result.Report.FatalStage = TEXT("worker_spawn");
		Result.Report.Error = TEXT("Failed to spawn compiler workers");
		return Result;
	}

	// Wait for workers to finish.
	double DispatchSeconds = 0.0;
	const bool bTimedOut = !PollUntilDone(Handlers, CoordView, TotalPSOs, DispatchSeconds);
	if (bTimedOut)
	{
		// Reap every child before reading diagnostics. Timed-out dispatches never publish shards.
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
		MarkCompileReportFatal(Result.Report, TEXT("worker_exit"), TEXT("Worker timeout or nonzero exit"));
	}
	HarvestShards(Handlers, SODBEntries, MissIndices, Job, Options.ExpectedProfileVersion, bPreserveTempDir, Result);
	// Shared counters are used only for live progress; reports drive final accounting.
	UE_LOGF(LogASDTool, Display,
		"  PerProcess: %d compiled, %d skipped unsupported, %d failed / %d requested in %.1f s (%d workers)",
		Result.Report.NumSucceeded, Result.Report.NumSkippedUnsupported, Result.Report.NumFailed, Result.Report.NumRequested,
		DispatchSeconds, NumWorkers);

	UE_LOGF(LogASDTool, Display, "  [Compile:PerProcess] %d PSO(s) compiled across %d shard(s)%ls",
		Result.Entries.Num(), Handlers.Num(), bTimedOut ? TEXT(" (partial -- timed out)") : TEXT(""));

	return Result;
}

//--------------------------------------------------------------------------------------------------
// CompileLocal -- compile one job on this machine, picking the backend.
//   InProcess -> spawn N compileworker children over a shared SODB region (the fast local path).
//   Exe       -> compatibility-testing backend only, not the production code path. It shells the
//               external D3D12StateObjectCompiler.exe and requires exact output membership.
//               Incomplete output is intentionally fatal and is never promoted to PART.
//--------------------------------------------------------------------------------------------------
FCompileDispatchResult CompileLocal(
	const TArray<FSODBEntry>& SODBEntries,
	TConstArrayView<int32> MissIndices,
	const ASDCore::FASDCompileJobItem& Job,
	const ASDCore::FApplicationDesc& AppDesc,
	const FCompileOptions& Options)
{
	FCompileDispatchResult Result;
	if (Options.Backend != ECompileBackend::InProcess)
	{
		Result.Report.RequestId = Job.OutputPath;
		Result.Report.BatchId = Job.OutputPath;
		Result.Report.NumRequested = MissIndices.Num();
	}
	switch (Options.Backend)
	{
	case ECompileBackend::InProcess:
		Result = CompilePerProcess(SODBEntries, MissIndices, Job, AppDesc, Options);
		break;

	case ECompileBackend::Exe:
	{
		if (MissIndices.IsEmpty())
		{
			break;
		}
		Result.Entries = CompileExe(SODBEntries, MissIndices, Job, AppDesc, Options, Result.Report.bFatal);
		// Exe has no outcome protocol: omissions cannot safely be classified as unsupported.
		// Exact membership is therefore required, which makes a legitimately incomplete result
		// (PSOs the compiler cannot build) fatal rather than PART. Accepted deliberately: Exe is
		// a local debug/testing backend, and classifying omissions would mean fabricating
		// outcomes. Promoting a valid subset to PART needs the local and host checks to agree
		// and is intentionally left to a separate change.
		TSet<FString> Expected;
		TSet<FString> Seen;
		for (int32 Index : MissIndices)
		{
			Expected.Add(GroupKeyToString(SODBEntries[Index].Key));
		}
		for (const FPSDBEntry& Entry : Result.Entries)
		{
			const FString Key = GroupKeyToString(Entry.GroupKey);
			if (!Expected.Contains(Key) || Seen.Contains(Key))
			{
				Result.Report.bFatal = true;
			}
			Seen.Add(Key);
		}
		Result.Report.NumSucceeded = Result.Entries.Num();
		if (Seen.Num() != MissIndices.Num())
		{
			Result.Report.bFatal = true;
		}
		if (Result.Report.bFatal)
		{
			MarkCompileReportFatal(Result.Report, TEXT("external_compile"), TEXT("External compiler setup, execution, finalization, or output membership failed"));
			Result.Report.NumSucceeded = 0;
			Result.Entries.Reset();
		}
		break;
	}

	default:
		checkNoEntry();
		MarkCompileReportFatal(Result.Report, TEXT("backend"), TEXT("Unknown compile backend"));
		break;
	}

	// Persist a report on every path, including setup failures and successful zero-work dispatches.
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(Job.OutputPath), true);
	if (!WriteCompileReport(Job.OutputPath + TEXT(".report.json"), Result.Report))
	{
		MarkCompileReportFatal(Result.Report, TEXT("report"), TEXT("Failed to write required local compile report"));
		Result.Entries.Reset();
	}
	return Result;
}

} // namespace ASDTool
