// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompilePipeline.h" 
#include "Commands/ASDToolCommands.h"   

#include "Setup/ASDCompileJobList.h"

// UBA controller interface.
#include "DistributedBuildControllerInterface.h"
#include "Features/IModularFeatures.h"
#include "Modules/ModuleManager.h"

// ASDTool helpers.
#include "Utils/ASDToolUtil.h"

// File-system helpers.
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

#include "Async/Future.h"

namespace ASDTool
{

// ================================================================================================
// AcquireUbaController -- load and initialize the supported UBA controller.
// ================================================================================================

IDistributedBuildController* AcquireUbaController(FString& OutError)
{
	// DesktopPlatform must be loaded before Horde login (FHordeHttpClient::Login uses
	// FDesktopPlatformModule::TryGet, which returns null unless the module is already loaded).
	FModuleManager::Get().LoadModule(TEXT("DesktopPlatform"));

	if (!FModuleManager::Get().LoadModule(FName(TEXT("UbaController"))))
	{
		OutError = TEXT("failed to load UbaController module");
		return nullptr;
	}

	TArray<IDistributedBuildController*> Controllers =
		IModularFeatures::Get().GetModularFeatureImplementations<IDistributedBuildController>(
			IDistributedBuildController::GetModularFeatureType());

	for (IDistributedBuildController* C : Controllers)
	{
		if (C && C->IsSupported())
		{
			C->InitializeController();
			UE_LOGF(LogASDTool, Display, "UBA: using controller '%ls'", *C->GetName());
			return C;
		}
	}

	OutError = TEXT("no supported IDistributedBuildController found");
	return nullptr;
}

// ================================================================================================
// SplitBatches -- split indices into chunks of at most BatchSize.
// ================================================================================================

static TArray<TArray<int32>> SplitBatches(TArray<int32> Indices, int32 BatchSize)
{
	TArray<TArray<int32>> Batches;
	const int32 NumTotal = Indices.Num();
	if (NumTotal == 0)
	{
		return Batches;
	}

	const int32 NumBatches = FMath::DivideAndRoundUp(NumTotal, BatchSize);
	Batches.Reserve(NumBatches);

	int32 Start = 0;
	for (int32 i = 0; i < NumBatches; ++i)
	{
		const int32 End = FMath::Min(Start + BatchSize, NumTotal);
		TArray<int32>& Batch = Batches.Emplace_GetRef();
		Batch.Append(Indices.GetData() + Start, End - Start);
		Start = End;
	}
	return Batches;
}

// ================================================================================================
// MakeUniqueTempDir -- create a unique shared directory next to the output.
// ================================================================================================

static FString MakeUniqueTempDir(const FString& JobOutputPath)
{
	return FPaths::GetPath(JobOutputPath)
		/ FString::Printf(TEXT(".uba_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
}

// ================================================================================================
// BuildCompileArgs -- build the command line for the selected worker backend.
// ================================================================================================

static FString BuildCompileArgs(ECompileBackend Backend, const FString& TempSODBPath, const FString& TempPSDBPath, const ASDCore::FASDCompileJobItem& Job, const ASDCore::FApplicationDesc& AppDesc)
{
	if (Backend == ECompileBackend::InProcess)
	{
		return FString::Printf(
			TEXT("compileworker -SODBPath=\"%s\" -OutputPath=\"%s\" -Plugin=\"%s\" -AdapterFamily=\"%s\" -ABI=%llu -Name=\"%s\" -ExeFilename=\"%s\" -AppVersion=%llu -Engine=\"%s\" -EngineVersion=%llu"),
			*TempSODBPath, *TempPSDBPath, *Job.PluginDLL,
			*Job.AdapterFamily, (unsigned long long)Job.ABI,
			*AppDesc.AppName, *AppDesc.ExeFilename, (unsigned long long)AppDesc.AppVersion,
			*AppDesc.EngineName, (unsigned long long)AppDesc.EngineVersion);
	}
	else
	{
		return FString::Printf(
			TEXT("compile \"%s\" \"%s\" --plugin \"%s\" --adapter-family \"%s\" --abi %llu --name \"%s\" --exe-filename \"%s\" --app-version %llu --engine \"%s\" --engine-version %llu"),
			*TempSODBPath, *TempPSDBPath, *Job.PluginDLL,
			*Job.AdapterFamily, (unsigned long long)Job.ABI,
			*AppDesc.AppName, *AppDesc.ExeFilename, (unsigned long long)AppDesc.AppVersion,
			*AppDesc.EngineName, (unsigned long long)AppDesc.EngineVersion);
	}
}

// ================================================================================================
// FindWorkerExePath -- resolve the worker executable for the selected backend.
// ================================================================================================

static FString FindWorkerExePath(ECompileBackend Backend)
{
	if (Backend == ECompileBackend::InProcess)
	{
		return FString(FPlatformProcess::ExecutablePath());
	}

	return FindAgilitySDKFile(TEXT("D3D12StateObjectCompiler.exe"));
}

// ================================================================================================
// RemapAndAppendFailures -- remap batch-local fail-file indices to global SODB indices.
// ================================================================================================
struct FRemappedFailureCounts
{
	int32 NumFailed = 0;
	int32 NumSkippedUnsupported = 0;
};

static FRemappedFailureCounts RemapAndAppendFailures(const FString& BatchFailPath, const TArray<int32>& GlobalIndices, FString& OutGlobalFail)
{
	FString Contents;
	if (!FFileHelper::LoadFileToString(Contents, *BatchFailPath))
	{
		return {};
	}

	FRemappedFailureCounts Counts;
	TArray<FString> Lines;
	Contents.ParseIntoArrayLines(Lines);
	for (const FString& Line : Lines)
	{
		const FString Trimmed = Line.TrimStartAndEnd();
		if (Trimmed.IsEmpty() || Trimmed.StartsWith(TEXT("#")))
		{
			continue;
		}
		const int32 ReasonOffset = Trimmed.Find(TEXT("reason="));
		FString Reason;
		if (ReasonOffset != INDEX_NONE)
		{
			Reason = Trimmed.Mid(ReasonOffset + 7);
			const int32 ReasonEnd = Reason.Find(TEXT(" "));
			if (ReasonEnd != INDEX_NONE)
			{
				Reason.LeftInline(ReasonEnd, EAllowShrinking::No);
			}
		}
		const bool bSkippedUnsupported = Reason == TEXT("unsupported");
		const int32 Eq = Trimmed.Find(TEXT("index="));
		if (Eq == INDEX_NONE)
		{
			continue;
		}
		// Split "index=<local>" from the trailing " hresult=0x..." remainder.
		FString Rest = Trimmed.RightChop(Eq + 6);   // +6 = len("index=")
		FString LocalStr  = Rest;
		FString HResultPart;
		const int32 Sp = Rest.Find(TEXT(" "));
		if (Sp != INDEX_NONE)
		{
			LocalStr    = Rest.Left(Sp);
			HResultPart = Rest.RightChop(Sp);       // includes leading space
		}
		// Require a complete decimal index before converting it; malformed text must not map to
		// an unrelated batch entry through Atoi's prefix parsing.
		if (LocalStr.IsEmpty())
		{
			UE_LOGF(LogASDTool, Warning, "  [UBA] Skipping malformed fail-file entry (empty index): '%ls'", *Trimmed);
			continue;
		}
		bool bValidIndex = true;
		for (TCHAR Character : LocalStr)
		{
			if (Character < TEXT('0') || Character > TEXT('9'))
			{
				bValidIndex = false;
				break;
			}
		}
		if (!bValidIndex)
		{
			UE_LOGF(LogASDTool, Warning, "  [UBA] Skipping malformed fail-file entry (unparseable index): '%ls'", *Trimmed);
			continue;
		}
		const int32 Local = FCString::Atoi(*LocalStr);
		if (!GlobalIndices.IsValidIndex(Local))
		{
			continue;
		}
		if (bSkippedUnsupported)
		{
			++Counts.NumSkippedUnsupported;
		}
		else
		{
			++Counts.NumFailed;
			OutGlobalFail += FString::Printf(TEXT("index=%d%s\n"), GlobalIndices[Local], *HResultPart);
		}
	}
	return Counts;
}

// Per-batch state tracked during UBA dispatch. This struct is an implementation detail --
// it needs the full FDistributedBuildTaskResult definition which lives in the UBA headers.
struct FUbaBatch
{
	FString TempSODBPath;
	FString TempPSDBPath;
	TFuture<FDistributedBuildTaskResult> UbaFuture;
};

// ================================================================================================
// DispatchUbaBatches  --  Phase 1: write a temp SODB per batch and enqueue a UBA task for each.
// Fills OutBatchesData (one FUbaBatch per batch). Returns false if a temp SODB write fails.
// ================================================================================================
static bool DispatchUbaBatches(
	IDistributedBuildController&        Controller,
	const TArray<FSODBEntry>&           SODBEntries,
	const TArray<TArray<int32>>&        Batches,
	const FString&                      TempDir,
	const FString&                      WorkerExe,
	ECompileBackend                     Backend,
	const ASDCore::FASDCompileJobItem&  Job,
	const ASDCore::FApplicationDesc&    Common,
	bool                                bUseVirtualFiles,
	TArray<FUbaBatch>&                  OutBatchesData)
{
	const int32 NumBatches = Batches.Num();
	OutBatchesData.Reserve(NumBatches);

	for (int32 i = 0; i < NumBatches; ++i)
	{
		const FString TempSODB = TempDir / FString::Printf(TEXT("batch_%d.sodb"), i);
		const FString TempPSDB = TempDir / FString::Printf(TEXT("batch_%d.psdb"), i);

		// Materialize the batch's entries into an SODB the compiler can consume.
		if (!WriteSODBEntries(TempSODB, SODBEntries, Batches[i]))
		{
			UE_LOGF(LogASDTool, Error, "  [UBA] Batch %d/%d: failed to write temp SODB %ls",
				i + 1, NumBatches, *TempSODB);

			// Earlier batches may already be running. Settle every future before the caller's
			// scope guard removes TempDir, otherwise agents can continue using deleted files.
			for (FUbaBatch& EnqueuedBatch : OutBatchesData)
			{
				EnqueuedBatch.UbaFuture.Get();
			}
			return false;
		}

		// Build the UBA task descriptor.
		FTaskCommandData TaskData;
		TaskData.Command           = WorkerExe;
		TaskData.WorkingDirectory  = FPaths::GetPath(WorkerExe);
		TaskData.ExtraCommandArgs  = BuildCompileArgs(Backend, TempSODB, TempPSDB, Job, Common);
		TaskData.Description       = FString::Printf(TEXT("ASD UBA %ls batch %d/%d"),
			*Job.AdapterFamily, i + 1, NumBatches);
		TaskData.DispatcherPID     = FPlatformProcess::GetCurrentProcessId();
		TaskData.AdditionalOutputFolders.Add(TempDir);

		// Virtual files: ship SODB bytes as InputFileData so the agent reads from memory.
		// Non-virtual: agent reads the real file path (must be accessible).
		TaskData.InputFileName  = TempSODB;
		TaskData.OutputFileName = TempPSDB;
		if (bUseVirtualFiles)
		{
			TArray<uint8> SodbBytes;
			if (FFileHelper::LoadFileToArray(SodbBytes, *TempSODB))
			{
				TaskData.InputFileData = MoveTemp(SodbBytes);
			}
			else
			{
				UE_LOGF(LogASDTool, Warning,
					"  [UBA] Batch %d/%d: failed to load temp SODB for virtual file transport; "
					"falling back to real file path (must be agent-accessible).",
					i + 1, NumBatches);
			}
		}

		// Provide a custom output validator so HandleUbaJobFinished can validate PSDB
		// format instead
		TaskData.OutputValidator = [](const FOutputDataValidationContext& Context) -> bool
		{
			// Uncompressed PSDB: SQLite header magic (16 bytes at offset 0).
			// "SQLite format 3\0"
			auto IsSqliteOutput = [](TArrayView<const uint8> Data) -> bool
			{
				static const uint8 SqliteMagic[16] = {'S','Q','L','i','t','e',' ','f','o','r','m','a','t',' ','3',0};
				return Data.Num() >= 16 &&
					FMemory::Memcmp(Data.GetData(), SqliteMagic, 16) == 0;
			};

			if (!Context.OutputData.IsEmpty())
			{
				return IsSqliteOutput(Context.OutputData);
			}

			if (Context.ExitCode == 0)
			{
				TUniquePtr<FArchive> FileReader(IFileManager::Get().CreateFileReader(*Context.OutputFileName));
				uint8 Header[16];
				if (FileReader && FileReader->TotalSize() >= UE_ARRAY_COUNT(Header))
				{
					FileReader->Serialize(Header, sizeof(Header));
					if (!FileReader->IsError())
					{
						return IsSqliteOutput(MakeArrayView(Header, UE_ARRAY_COUNT(Header)));
					}
				}
			}

			return false;
		};

		FUbaBatch& Batch = OutBatchesData.Emplace_GetRef();
		Batch.TempSODBPath = TempSODB;
		Batch.TempPSDBPath = TempPSDB;
		Batch.UbaFuture    = Controller.EnqueueTask(TaskData);
	}
	return true;
}

// ================================================================================================
// CollectUbaResults  --  Phase 2: wait for every task, read back each PSDB shard, and aggregate
// per-PSO failures (remapped batch-local -> global) into the job-level <OutputPath>.fail.
// ================================================================================================
static FCompileDispatchResult CollectUbaResults(
	TArray<FUbaBatch>&                  BatchesData,
	const TArray<TArray<int32>>&        Batches,
	const ASDCore::FASDCompileJobItem&  Job,
	uint64                              ExpectedProfileVersion)
{
	FCompileDispatchResult Result;
	const int32 NumBatches = BatchesData.Num();
	TArray<FPSDBEntry> CombinedResult;
	FString GlobalFailContent;          // aggregated per-PSO failures, global SODB indices
	int32 NumSucceeded = 0;

	for (int32 i = 0; i < NumBatches; ++i)
	{
		FUbaBatch& B = BatchesData[i];
		FDistributedBuildTaskResult TaskResult = B.UbaFuture.Get();
		const bool bTaskOk = TaskResult.bCompleted && TaskResult.ReturnCode == 0;

		if (!bTaskOk)
		{
			UE_LOGF(LogASDTool, Warning, "  [UBA] Batch %d/%d FAILED (exit=%d completed=%d) -- logging %d PSO(s) as failed",
				i + 1, NumBatches, TaskResult.ReturnCode, TaskResult.bCompleted ? 1 : 0, Batches[i].Num());
			Result.NumFailed += Batches[i].Num();
			// The worker only exits non-zero on setup failure, so a failed task is an
			// infrastructure error, not a per-PSO compile failure.
			Result.bDispatchFailed = true;
			// Record every PSO in the failed batch so they appear in the .fail file rather
			// than silently vanishing from the output. Use E_FAIL as a synthetic HRESULT.
			for (int32 GlobalIdx : Batches[i])
			{
				GlobalFailContent += FString::Printf(TEXT("index=%d hresult=0x%08X\n"), GlobalIdx, (uint32)E_FAIL);
			}
			continue;
		}

		// When using virtual files (ShouldWriteToDisk=false), the output data arrives
		// via TaskResult.OutputData rather than being written to disk by the agent.
		// Materialize it so ReadPSDBEntries can find it at the expected path. 
		// It reads sql directly from file path
		if (TaskResult.OutputData.Num() > 0)
		{
			FFileHelper::SaveArrayToFile(TaskResult.OutputData, *B.TempPSDBPath);
		}

		// Read the compiled PSDB shard written by the agent.
		TArray<FPSDBEntry> BatchEntries;
		FPSDBMetadata ShardMeta;
		const bool bReadOk = ReadPSDBEntries(B.TempPSDBPath, EPSDBBackend::Sql, ShardMeta, BatchEntries);
		const bool bShardProfileOk = bReadOk &&
			(ShardMeta.AppProfileVersion == ExpectedProfileVersion);
		if (bShardProfileOk)
		{
			CombinedResult.Append(MoveTemp(BatchEntries));
			++NumSucceeded;
		}
		else
		{
			if (bReadOk && !bShardProfileOk)
			{
				ReportProfileVersionMismatch(ShardMeta.AppProfileVersion, ExpectedProfileVersion, B.TempPSDBPath);
			}
			// The shard is unusable; count the whole batch once and do not parse its fail file.
			UE_LOGF(LogASDTool, Warning, "  [UBA] Batch %d/%d: failed to read PSDB result %ls",
				i + 1, NumBatches, *B.TempPSDBPath);
			Result.NumFailed += Batches[i].Num();
			Result.bDispatchFailed = true;
			for (int32 GlobalIdx : Batches[i])
			{
				GlobalFailContent += FString::Printf(TEXT("index=%d hresult=0x%08X\n"), GlobalIdx, (uint32)E_FAIL);
			}
			continue;
		}

		// Per-PSO failures the worker recorded, remapped from batch-local to global SODB indices.
		const FRemappedFailureCounts Counts = RemapAndAppendFailures(
			B.TempPSDBPath + TEXT(".fail"), Batches[i], GlobalFailContent);
		Result.NumFailed += Counts.NumFailed;
		Result.NumSkippedUnsupported += Counts.NumSkippedUnsupported;
	}

	if (!GlobalFailContent.IsEmpty())
	{
		const FString JobFailPath = Job.OutputPath + TEXT(".fail");
		FFileHelper::SaveStringToFile(GlobalFailContent, *JobFailPath);
		UE_LOGF(LogASDTool, Warning, "  [UBA] per-PSO compile failure(s) logged in %ls", *JobFailPath);
	}

	UE_LOGF(LogASDTool, Display,
		"  [UBA] %d PSO(s) compiled for %ls (ABI %llu) -- %d batch(es) OK, %d skipped unsupported, %d fatal PSO failures",
		CombinedResult.Num(), *Job.AdapterFamily, Job.ABI, NumSucceeded, Result.NumSkippedUnsupported, Result.NumFailed);

	Result.Entries = MoveTemp(CombinedResult);
	return Result;
}

FCompileDispatchResult CompileUBA(
	IDistributedBuildController& Controller,
	const TArray<FSODBEntry>& SODBEntries,
	TConstArrayView<int32> IndicesToCompileView,
	const ASDCore::FASDCompileJobItem& Job,
	const ASDCore::FApplicationDesc& Common,
	uint64 ExpectedProfileVersion,
	ECompileBackend Backend,
	int32 BatchSize)
{
	FCompileDispatchResult Result;
	BatchSize = FMath::Max(1, BatchSize);
	TArray<int32> IndicesToCompile(IndicesToCompileView);

	// Fast path: nothing to compile.
	if (IndicesToCompile.IsEmpty())
	{
		UE_LOGF(LogASDTool, Display, "  [UBA] No misses to compile for %ls (ABI %llu)",
			*Job.AdapterFamily, Job.ABI);
		return {};
	}

	const FString WorkerExe = FindWorkerExePath(Backend);
	if (WorkerExe.IsEmpty())
	{
		UE_LOGF(LogASDTool, Error, "  [UBA] Worker executable not found for backend '%ls' -- cannot dispatch.",
			ASDTool::CompileBackendToString(Backend));
		Result.bDispatchFailed = true;
		return Result;
	}

	// Split misses into batches.
	TArray<TArray<int32>> Batches = SplitBatches(MoveTemp(IndicesToCompile), BatchSize);
	const int32 NumBatches = Batches.Num();

	UE_LOGF(LogASDTool, Display, "  [UBA] Compiling for %ls (ABI %llu) across %d batch(es) of up to %d PSOs each",
		*Job.AdapterFamily, Job.ABI, NumBatches, BatchSize);

	// Temp directories are created next to the job output path (shared -- agents can write there).
	const FString TempDir = MakeUniqueTempDir(Job.OutputPath);
	const bool bUseVirtualFiles = Controller.SupportsVirtualFiles();
	if (!IFileManager::Get().MakeDirectory(*TempDir, /*Tree=*/true))
	{
		UE_LOGF(LogASDTool, Error, "  [UBA] Failed to create temp directory %ls", *TempDir);
		Result.bDispatchFailed = true;
		return Result;
	}
	ON_SCOPE_EXIT
	{
		IFileManager::Get().DeleteDirectory(*TempDir, /*RequireExists=*/false, /*Tree=*/true);
	};

	// Phase 1: write a temp SODB per batch and enqueue a UBA task for each.
	TArray<FUbaBatch> BatchesData;
	if (!DispatchUbaBatches(Controller, SODBEntries, Batches, TempDir, WorkerExe,
		Backend, Job, Common, bUseVirtualFiles, BatchesData))
	{
		Result.bDispatchFailed = true;
		return Result;
	}

	// Phase 2: wait for every task, read back shards, aggregate per-PSO failures.
	return CollectUbaResults(BatchesData, Batches, Job, ExpectedProfileVersion);
}


} // namespace ASDTool