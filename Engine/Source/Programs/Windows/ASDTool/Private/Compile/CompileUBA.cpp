// Copyright Epic Games, Inc. All Rights Reserved.
#include "CompilePipeline.h"
#include "CompileProtocol.h"
#include "Commands/ASDToolCommands.h"
#include "Setup/ASDCompileJobList.h"
#include "Utils/ASDToolUtil.h"
#include "DistributedBuildControllerInterface.h"
#include "Features/IModularFeatures.h"
#include "Modules/ModuleManager.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/CriticalSection.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "Async/Future.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Tasks/Task.h"
#include <atomic>

namespace ASDTool
{
IDistributedBuildController* AcquireUbaController(FString& OutError)
{
	FModuleManager::Get().LoadModule(TEXT("DesktopPlatform"));
	if (!FModuleManager::Get().LoadModule(FName(TEXT("UbaController"))))
	{
		OutError = TEXT("failed to load UbaController module");
		return nullptr;
	}
	TArray<IDistributedBuildController*> Controllers = IModularFeatures::Get().GetModularFeatureImplementations<IDistributedBuildController>(IDistributedBuildController::GetModularFeatureType());
	for (IDistributedBuildController* Controller : Controllers)
	{
		if (Controller && Controller->IsSupported())
		{
			// Order matters: SupportsVirtualFiles() reports the state of the dispatcher thread
			// that InitializeController() creates, so querying first would always answer false.
			// A controller rejected here stays initialized -- IDistributedBuildController has no
			// teardown entry point, and re-initializing one trips an ensure. Module shutdown
			// owns the lifetime.
			Controller->InitializeController();
			if (!Controller->SupportsVirtualFiles())
			{
				continue;
			}
			UE_LOGF(LogASDTool, Display, "UBA: using controller '%ls'", *Controller->GetName());
			return Controller;
		}
	}
	OutError = TEXT("no supported virtual-file IDistributedBuildController found");
	return nullptr;
}

static bool IsSqliteOutput(TConstArrayView<uint8> Data)
{
	static const uint8 Magic[16] = {'S','Q','L','i','t','e',' ','f','o','r','m','a','t',' ','3',0};
	return Data.Num() >= UE_ARRAY_COUNT(Magic) && FMemory::Memcmp(Data.GetData(), Magic, sizeof(Magic)) == 0;
}

static bool FileLooksLikeSqlite(const FString& Path)
{
	TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*Path));
	uint8 Header[16];
	if (!Reader || Reader->TotalSize() < sizeof(Header) || Reader->TotalSize() > MAX_int32)
	{
		return false;
	}
	Reader->Serialize(Header, sizeof(Header));
	return !Reader->IsError() && IsSqliteOutput(MakeArrayView(Header));
}

// Slots are allocated before enqueue and never moved. Each callback writes exactly one slot.
struct FUbaBatch
{
	int32 BatchIndex = INDEX_NONE;
	FString RequestId;
	FString BatchId;
	FString OutputPath;
	TArray<FString> ExpectedKeys;
	FTaskCommandData Command;
	FDistributedBuildTaskResult Result{0, false, {}};
	// -1 means the controller never invoked our validator; fail closed in that case.
	std::atomic<int32> ValidationStatus{-1};
	UE::Tasks::FTaskEvent Complete{TEXT("ASD UBA batch complete")};

	~FUbaBatch()
	{
		Complete.Trigger();
	}
};
struct FUbaDispatchState
{
	FString TempDir;
	FString OutputPath;
	FString RequestId;
	FString Error;
	int32 NumRequested = 0;
	bool bShardsInMemory = true;
	TArray<TUniquePtr<FUbaBatch>> Batches;
	UE::Tasks::FTaskEvent SubmittedAndComplete{TEXT("ASD UBA submission sealed and drained")};
};

static FString BuildCompileArgs(const FString& SODBPath, const FUbaBatch& Batch,
	const ASDCore::FASDCompileJobItem& Job, const ASDCore::FApplicationDesc& Common, bool bSubset)
{
	FString Args = FString::Printf(
		TEXT("compileworker -traceautostart=0 -SODBPath=\"%s\" -OutputPath=\"%s\" -Plugin=\"%s\" -AdapterFamily=\"%s\" -ABI=%llu -Name=\"%s\" -ExeFilename=\"%s\" -AppVersion=%llu -Engine=\"%s\" -EngineVersion=%llu -RequestId=\"%s\" -BatchId=\"%s\""),
		*SODBPath, *Batch.OutputPath, *Job.PluginDLL, *Job.AdapterFamily, Job.ABI,
		*Common.AppName, *Common.ExeFilename, Common.AppVersion, *Common.EngineName, Common.EngineVersion,
		*Batch.RequestId, *Batch.BatchId);
	if (bSubset)
	{
		Args += FString::Printf(TEXT(" -SelectionPath=\"%s\""), *Batch.Command.InputFileName);
	}
	return Args;
}

static bool PrepareBatches(FUbaDispatchState& State, const TArray<FSODBEntry>& Entries,
	TConstArrayView<int32> Indices, const FSharedSODBSplit& Split,
	const ASDCore::FASDCompileJobItem& Job, const ASDCore::FApplicationDesc& Common)
{
	TArray<int32> ValidatedIndices;
	if (!ResolveCompileSelection(Entries, nullptr, ValidatedIndices, State.Error))
	{
		return false;
	}
	TSet<int32> Requested;
	for (int32 Index : Indices)
	{
		if (!Entries.IsValidIndex(Index) || Requested.Contains(Index))
		{
			State.Error = TEXT("Invalid or duplicate compile index");
			return false;
		}
		Requested.Add(Index);
	}
	TSet<int32> Coverage;
	for (const TArray<int32>& Batch : Split.Batches)
	{
		for (int32 Index : Batch)
		{
			if (!Entries.IsValidIndex(Index) || Coverage.Contains(Index))
			{
				State.Error = TEXT("Shared SODB split has invalid or duplicate membership");
				return false;
			}
			Coverage.Add(Index);
		}
	}
	if (Split.Dir.IsEmpty() || Coverage.Num() != Entries.Num())
	{
		State.Error = TEXT("UBA requires a complete shared SODB split");
		return false;
	}
	for (int32 BatchIndex = 0; BatchIndex < Split.Batches.Num(); ++BatchIndex)
	{
		const TArray<int32>& Members = Split.Batches[BatchIndex];
		TArray<FString> ExpectedKeys;
		for (int32 Index : Members)
		{
			if (Requested.Contains(Index))
			{
				ExpectedKeys.Add(GroupKeyToString(Entries[Index].Key));
			}
		}
		if (ExpectedKeys.IsEmpty())
		{
			continue;
		}
		TUniquePtr<FUbaBatch> Batch = MakeUnique<FUbaBatch>();
		Batch->ExpectedKeys = MoveTemp(ExpectedKeys);
		Batch->BatchIndex = BatchIndex;
		Batch->RequestId = State.RequestId;
		Batch->BatchId = FString::FromInt(BatchIndex);
		Batch->OutputPath = State.TempDir / FString::Printf(TEXT("batch_%d.psdb"), BatchIndex);
		FTaskCommandData& Command = Batch->Command;
		Command.Command = FPlatformProcess::ExecutablePath();
		Command.WorkingDirectory = FPaths::GetPath(Command.Command);
		Command.DispatcherPID = FPlatformProcess::GetCurrentProcessId();
		Command.OutputFileName = Batch->OutputPath;
		Command.AdditionalOutputFolders.Add(State.TempDir);
		// Never register the shared SODB as a task's primary virtual input.
		Command.InputFileName = State.TempDir / FString::Printf(TEXT("batch_%d.request.json"), BatchIndex);
		const bool bSubset = Batch->ExpectedKeys.Num() != Members.Num();
		if (bSubset)
		{
			FCompileRequest Request{Batch->RequestId, Batch->BatchId, Batch->ExpectedKeys};
			if (!SerializeCompileRequest(Request, Command.InputFileData, State.Error))
			{
				return false;
			}
		}
		else
		{
			// Full batch: no selection option; the unique dummy input remains virtual.
			Command.InputFileData.Add(0);
		}
		const FString SODBPath = Split.Dir / FString::Printf(TEXT("batch_%d.sodb"), BatchIndex);
		if (!FPaths::FileExists(SODBPath))
		{
			State.Error = FString::Printf(TEXT("Missing shared batch SODB: %s"), *SODBPath);
			return false;
		}
		Command.ExtraCommandArgs = BuildCompileArgs(SODBPath, *Batch, Job, Common, bSubset);
		Command.Description = FString::Printf(TEXT("ASD UBA %s batch %d"), *Job.AdapterFamily, BatchIndex);
		FUbaBatch* StableBatch = Batch.Get();
		Command.OutputValidator = [StableBatch](const FOutputDataValidationContext& Context)
		{
			// The controller masks some exit statuses; test the real status before disk fallback.
			const bool bValid = Context.ExitCode == 0
				&& (Context.OutputData.IsEmpty() ? FileLooksLikeSqlite(Context.OutputFileName) : IsSqliteOutput(Context.OutputData));
			StableBatch->ValidationStatus.store(bValid ? 1 : 0, std::memory_order_release);
			return bValid;
		};
		State.Batches.Add(MoveTemp(Batch));
	}
	return true;
}

static void MarkFatal(FCompileDispatchResult& Result, const FString& Stage, const FString& Error)
{
	MarkCompileReportFatal(Result.Report, Stage, Error);
	UE_LOGF(LogASDTool, Error, "UBA %ls: %ls", *Stage, *Error);
}

static FCompileDispatchResult CollectUbaResults(FUbaDispatchState& State)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(CompileUBA_Collect);
	FCompileDispatchResult Result;
	Result.UbaTempDir = State.TempDir;
	Result.Report.RequestId = State.RequestId;
	Result.Report.BatchId = TEXT("job");
	Result.Report.NumRequested = State.NumRequested;
	if (!State.Error.IsEmpty())
	{
		MarkFatal(Result, TEXT("dispatch"), State.Error);
	}
	for (TUniquePtr<FUbaBatch>& BatchPtr : State.Batches)
	{
		FUbaBatch& Batch = *BatchPtr;
		FCompileReport Report;
		FString Error;
		if (!ReadCompileReport(Batch.OutputPath + TEXT(".report.json"), Report, Error)
			|| !ValidateCompileReportData(Report, Batch.RequestId, Batch.BatchId, Batch.ExpectedKeys, Error))
		{
			MarkFatal(Result, TEXT("report"), Error);
			continue;
		}
		// Retain trustworthy observed outcomes even if finalization or a late process exit failed.
		Result.Report.NumFailed += Report.NumFailed;
		Result.Report.NumSkippedUnsupported += Report.NumSkippedUnsupported;
		Result.Report.Outcomes.Append(MoveTemp(Report.Outcomes));
		if (Report.bFatal)
		{
			MarkFatal(Result, Report.FatalStage, Report.Error);
			continue;
		}
		if (!Batch.Result.bCompleted || Batch.Result.ReturnCode != 0
			|| Batch.ValidationStatus.load(std::memory_order_acquire) != 1)
		{
			MarkFatal(Result, TEXT("dispatch"), FString::Printf(TEXT("Batch %d did not complete successfully"), Batch.BatchIndex));
			continue;
		}
		if (Report.NumSucceeded == 0)
		{
			continue;
		}
		if (State.bShardsInMemory)
		{
			if (IsSqliteOutput(Batch.Result.OutputData))
			{
				Result.ShardPSDBBytes.Add(MoveTemp(Batch.Result.OutputData));
			}
			else
			{
				TArray<uint8> Bytes;
				if (!FileLooksLikeSqlite(Batch.OutputPath) || !FFileHelper::LoadFileToArray(Bytes, *Batch.OutputPath) || !IsSqliteOutput(Bytes))
				{
					MarkFatal(Result, TEXT("capture"), TEXT("Missing or invalid finalized PSDB shard"));
					continue;
				}
				Result.ShardPSDBBytes.Add(MoveTemp(Bytes));
			}
		}
		else
		{
			if (!Batch.Result.OutputData.IsEmpty()
				&& (!IsSqliteOutput(Batch.Result.OutputData) || !FFileHelper::SaveArrayToFile(Batch.Result.OutputData, *Batch.OutputPath)))
			{
				MarkFatal(Result, TEXT("capture"), TEXT("Could not save finalized PSDB shard"));
				continue;
			}
			if (!FileLooksLikeSqlite(Batch.OutputPath))
			{
				MarkFatal(Result, TEXT("capture"), TEXT("Missing or invalid finalized PSDB shard"));
				continue;
			}
			Result.ShardPSDBPaths.Add(Batch.OutputPath);
		}
		Result.Report.NumSucceeded += Report.NumSucceeded;
	}
	if (Result.Report.bFatal)
	{
		Result.ShardPSDBBytes.Reset();
		Result.ShardPSDBPaths.Reset();
	}
	if (!WriteCompileReport(State.OutputPath + TEXT(".report.json"), Result.Report))
	{
		MarkFatal(Result, TEXT("report"), TEXT("Could not write required aggregate compile report"));
	}
	UE_LOGF(LogASDTool, Display, "  [UBA] %d batches: %d compiled, %d unsupported, %d failed; fatal=%d",
		State.Batches.Num(), Result.Report.NumSucceeded, Result.Report.NumSkippedUnsupported, Result.Report.NumFailed, Result.Report.bFatal);
	return Result;
}

UE::Tasks::TTask<FCompileDispatchResult> CompileUBA(IDistributedBuildController& Controller,
	const TArray<FSODBEntry>& SODBEntries, TConstArrayView<int32> IndicesToCompile,
	const ASDCore::FASDCompileJobItem& Job, const ASDCore::FApplicationDesc& Common,
	const FUbaCompileOptions& Options, const FSharedSODBSplit& SharedSplit)
{
	// Dispatch only: batch preparation, request serialization and enqueue. The compile itself runs
	// remotely and is accounted for under CompileUBA_Collect, which waits on the batch results.
	TRACE_CPUPROFILER_EVENT_SCOPE(CompileUBA_Submit);
	TSharedRef<FUbaDispatchState, ESPMode::ThreadSafe> State = MakeShared<FUbaDispatchState, ESPMode::ThreadSafe>();
	State->RequestId = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	State->OutputPath = Job.OutputPath;
	State->NumRequested = IndicesToCompile.Num();
	State->bShardsInMemory = Options.bShardsInMemory;
	// Transient shards stay under the run-owned Temp root and the per-job backend leaf.
	State->TempDir = ASDTool::MakeCompileJobTempDirectory(Options.TempRoot, Job.AdapterFamily, Job.ABI, Options.JobIndex, TEXT("uba"));
	if (!Controller.SupportsVirtualFiles())
	{
		State->Error = TEXT("UBA compilation requires virtual file support");
	}
	else if (!IFileManager::Get().MakeDirectory(*State->TempDir, true))
	{
		State->Error = TEXT("Could not create UBA temporary directory");
	}
	else if (!IndicesToCompile.IsEmpty())
	{
		PrepareBatches(*State, SODBEntries, IndicesToCompile, SharedSplit, Job, Common);
	}
	// Register dependencies before any Then; callbacks may execute inline and invalidate Future.
	for (const TUniquePtr<FUbaBatch>& Batch : State->Batches)
	{
		State->SubmittedAndComplete.AddPrerequisites(UE::Tasks::Prerequisites(Batch->Complete));
	}
	UE::Tasks::TTask<FCompileDispatchResult> Completion = UE::Tasks::Launch(TEXT("ASD collect UBA results"),
		[State]() { return CollectUbaResults(*State); }, UE::Tasks::Prerequisites(State->SubmittedAndComplete));
	bool bEnqueueFailed = !State->Error.IsEmpty();
	for (int32 Index = 0; Index < State->Batches.Num(); ++Index)
	{
		FUbaBatch& Batch = *State->Batches[Index];
		if (bEnqueueFailed)
		{
			Batch.Complete.Trigger();
			continue;
		}
		TFuture<FDistributedBuildTaskResult> Future;
		{
			static FCriticalSection EnqueueLock; // UbaController pending queue is SPSC.
			FScopeLock Lock(&EnqueueLock);
			Future = Controller.EnqueueTask(Batch.Command);
		}
		if (!Future.IsValid())
		{
			State->Error = TEXT("UBA rejected a batch enqueue");
			bEnqueueFailed = true;
			Batch.Complete.Trigger();
			continue;
		}
		Future.Then([State, Index](TFuture<FDistributedBuildTaskResult> Ready)
		{
			// Only move the already-ready result and signal; no IO/merge on controller thread.
			FUbaBatch& Completed = *State->Batches[Index];
			Completed.Result = Ready.Consume();
			Completed.Complete.Trigger();
		});
	}
	State->SubmittedAndComplete.Trigger();
	return Completion;
}
} // namespace ASDTool
