// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompilePipeline.h"  // CompileUBA, ECompileBackend, ASDCore types
#include "Commands/ASDToolCommands.h"   // LogASDTool

#include "ASDCompileJobList.h"

// UBA controller interface (header-only module, no shadowing concern).
#include "DistributedBuildControllerInterface.h"
#include "Features/IModularFeatures.h"
#include "Modules/ModuleManager.h"

// ASDTool helpers.
#include "Utils/ASDToolUtil.h"                // FindAgilitySDKFile

// File system.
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
// AcquireUbaController  --  load the UbaController plugin module and return the first supported
// IDistributedBuildController, initialized. All UBA/Horde plumbing is confined to this file.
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
// SplitBatches  --  split a flat index array into roughly-equal chunks of at most BatchSize.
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
// MakeUniqueTempDir  --  unique directory next to the job output (shared path, agent-accessible).
// ================================================================================================

static FString MakeUniqueTempDir(const FString& JobOutputPath)
{
	return FPaths::GetPath(JobOutputPath)
		/ FString::Printf(TEXT(".uba_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
}

// ================================================================================================
// BuildCompileArgs  --  worker command line for the selected compile backend.
//
//   Exe       -> D3D12StateObjectCompiler.exe: CLI11 `compile <sodb> <psdb> --flag value` form.
//   InProcess -> ASDTool.exe: FParse `compileworker -Flag=value` worker form. ASDTool ignores the
//                UBA-injected -TimeToLive flag that the CLI11 compiler rejects.
//
// DEFERRED: manual quoting needs a shared Windows argv quoting/parser helper.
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
// FindWorkerExePath  --  resolve the worker executable for the selected compile backend.
//   Exe       -> D3D12StateObjectCompiler.exe in the AgilitySDK directories.
//   InProcess -> the running ASDTool.exe (FPlatformProcess::ExecutablePath()).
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
// RemapAndAppendFailures  --  a file-mode worker writes per-PSO failures to <PSDB>.fail using SODB-
// local indices (0..N within its batch SODB). Translate each back to the global SODB index via the
// batch's GlobalIndices map and append to the job-level .fail accumulator.
// ================================================================================================
static void RemapAndAppendFailures(const FString& BatchFailPath, const TArray<int32>& GlobalIndices, FString& OutGlobalFail)
{
	FString Contents;
	if (!FFileHelper::LoadFileToString(Contents, *BatchFailPath))
	{
		return;   // no failures recorded for this batch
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
		// Atoi returns 0 on invalid input; a malformed line would silently map to GlobalIndices[0].
		// Guard: if Atoi returns 0 but the string isn't literally "0", the line is unparseable.
		const int32 Local = FCString::Atoi(*LocalStr);
		if (Local == 0 && (LocalStr.IsEmpty() || LocalStr[0] != TEXT('0')))
		{
			UE_LOGF(LogASDTool, Warning, "  [UBA] Skipping malformed fail-file entry (unparseable index): '%ls'", *Trimmed);
			continue;
		}
		if (!GlobalIndices.IsValidIndex(Local))
		{
			continue;
		}
		OutGlobalFail += FString::Printf(TEXT("index=%d%s\n"), GlobalIndices[Local], *HResultPart);
	}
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
static TArray<FPSDBEntry> CollectUbaResults(
	TArray<FUbaBatch>&                  BatchesData,
	const TArray<TArray<int32>>&        Batches,
	const ASDCore::FASDCompileJobItem&  Job,
	uint64                              ExpectedProfileVersion)
{
	const int32 NumBatches = BatchesData.Num();
	TArray<FPSDBEntry> CombinedResult;
	FString GlobalFailContent;          // aggregated per-PSO failures, global SODB indices
	int32 NumSucceeded = 0;
	int32 NumFailed    = 0;

	for (int32 i = 0; i < NumBatches; ++i)
	{
		FUbaBatch& B = BatchesData[i];
		FDistributedBuildTaskResult TaskResult = B.UbaFuture.Get();
		const bool bTaskOk = TaskResult.bCompleted && TaskResult.ReturnCode == 0;

		if (!bTaskOk)
		{
			UE_LOGF(LogASDTool, Warning, "  [UBA] Batch %d/%d FAILED (exit=%d completed=%d) -- logging %d PSO(s) as failed",
				i + 1, NumBatches, TaskResult.ReturnCode, TaskResult.bCompleted ? 1 : 0, Batches[i].Num());
			++NumFailed;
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
			UE_LOGF(LogASDTool, Warning, "  [UBA] Batch %d/%d: failed to read PSDB result %ls",
				i + 1, NumBatches, *B.TempPSDBPath);
			++NumFailed;
		}

		// Per-PSO failures the worker recorded, remapped from batch-local to global SODB indices.
		RemapAndAppendFailures(B.TempPSDBPath + TEXT(".fail"), Batches[i], GlobalFailContent);
	}

	if (!GlobalFailContent.IsEmpty())
	{
		const FString JobFailPath = Job.OutputPath + TEXT(".fail");
		FFileHelper::SaveStringToFile(GlobalFailContent, *JobFailPath);
		UE_LOGF(LogASDTool, Warning, "  [UBA] per-PSO compile failure(s) logged in %ls", *JobFailPath);
	}

	UE_LOGF(LogASDTool, Display, "  [UBA] %d PSO(s) compiled for %ls (ABI %llu) -- %d batch(es) OK, %d failed",
		CombinedResult.Num(), *Job.AdapterFamily, Job.ABI, NumSucceeded, NumFailed);

	return CombinedResult;
}

TArray<FPSDBEntry> CompileUBA(
	IDistributedBuildController& Controller,
	const TArray<FSODBEntry>& SODBEntries,
	TConstArrayView<int32> IndicesToCompileView,
	const ASDCore::FASDCompileJobItem& Job,
	const ASDCore::FApplicationDesc& Common,
	uint64 ExpectedProfileVersion,
	ECompileBackend Backend,
	int32 BatchSize)
{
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
		return {};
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
		return {};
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
		return {};
	}

	// Phase 2: wait for every task, read back shards, aggregate per-PSO failures.
	return CollectUbaResults(BatchesData, Batches, Job, ExpectedProfileVersion);
}


} // namespace ASDTool