// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Commands/ASDToolCommands.h"
#include "CompilerContext.h"

#include "CompileProtocol.h"
#include "ASDFiles/PSDBFile.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeExit.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMemory.h"

#include "Setup/ASDCompileJobList.h"
#include "ASDFiles/SODBFile.h"
#include "SODBSharedRegion.h"

namespace ASDTool
{

// compileworker -- spawned-child in-process compile leaf. Compiles a batch of PSOs and writes a
// PSDB to -OutputPath. Two input transports, picked by which flag is present:
//   * shared region (-SharedSODBName / -SharedSODBSize): local PerProcess fan-out. N workers share
//        one region and claim PSO indices atomically; shared counters are progress only.
//   * SODB file (-SODBPath): remote UBA worker. Optional -SelectionPath JSON selects full GroupKeys.
// Both transports write authoritative per-key non-success outcomes to <OutputPath>.report.json.
// Identity (-Name/-ExeFilename/-Engine) + target (-Plugin/-AdapterFamily/-ABI) come via flags.
// Silent on success; a fatal setup error writes a <OutputPath>.err sentinel and exits non-zero.
// Not user-facing; only invoked by the local (CompileLocal) and UBA (CompileUBA) dispatchers.

/** Claims PSO indices atomically from a FSODBSharedView and builds the per-PSO stream (or
 *  partial-program descriptor) into owned scratch storage. Worker shared-mode only -- the sole
 *  consumer of the shared-memory transport, so it lives here rather than in the kernel (which
 *  stays transport-agnostic). */
class FSharedViewItemSource : public ICompileItemSource
{
public:
	explicit FSharedViewItemSource(FSODBSharedView& InSharedView)
		: SharedView(InSharedView)
	{
		StreamScratch.Reserve(2048);
		InputElementsScratch.Reserve(32);
	}

	virtual bool Next(FCompileItem& Out) override
	{
		const int32 Index = SharedView.ClaimNextIndex();
		if (Index < 0)
		{
			return false;
		}

		Out = {};
		Out.SourceIndex = Index;
		CurrentKey = SharedView.GetGroupKey(Index);

		if (SharedView.GetEntryType(Index) == ESODBEntryType::Partial)
		{
			// An empty StateObjectDesc makes the compile loop report this key as malformed input.
			Out.Type = ECompileItemType::StateObject;
			Out.GroupKey.pKey = CurrentKey.GetData();
			Out.GroupKey.KeySize = CurrentKey.Num();
			PartialBuilder = FPartialProgramDesc();
			if (SharedView.BuildPartialEntry(Index, PartialEntry) && PartialBuilder.Build(PartialEntry))
			{
				Out.Version = PartialEntry.Version;
				Out.SourceEntry = &PartialEntry;
				Out.StateObjectDesc = PartialBuilder.GetDesc();
			}
			return true;
		}

		const uint8* KeyPtr  = nullptr;
		uint32       KeySize = 0;
		if (!SharedView.BuildStreamForCompile(Index, StreamScratch, InputElementsScratch,
				KeyPtr, KeySize, Out.Version))
		{
			// Preserve the key even when stream reconstruction fails.
			Out.GroupKey.pKey = CurrentKey.GetData();
			Out.GroupKey.KeySize = CurrentKey.Num();
			Out.StreamDesc = D3D12_PIPELINE_STATE_STREAM_DESC{};
			return true;
		}

		Out.GroupKey.pKey    = KeyPtr;
		Out.GroupKey.KeySize = KeySize;
		Out.StreamDesc.SizeInBytes                    = StreamScratch.Num();
		Out.StreamDesc.pPipelineStateSubobjectStream = StreamScratch.GetData();
		return true;
	}

	TConstArrayView<uint8> GetCurrentKey() const
	{
		return CurrentKey;
	}

private:
	TConstArrayView<uint8> CurrentKey;
	FSODBSharedView&                 SharedView;
	TArray<uint8>                    StreamScratch;
	TArray<D3D12_INPUT_ELEMENT_DESC> InputElementsScratch;

	// The partial descriptor points into PartialEntry; both stay valid until the next Next().
	FSODBEntry                       PartialEntry;
	FPartialProgramDesc              PartialBuilder;
};

struct FCompileWorkerArgs
{
	FString OutputPath;          // Where this worker writes its PSDB (required).

	// Identity + target (flags). The kernel builds D3D12_APPLICATION_DESC from the identity.
	FString AppName;
	FString ExeFilename;
	FString EngineName;
	uint64  AppVersion = 0;
	uint64  EngineVersion = 0;
	FString PluginDLL;
	FString AdapterFamily;
	uint64  ABI = 0;

	// Shared-region transport (local PerProcess).
	FString SharedSODBName;
	uint64  SharedSODBSize = 0;

	// Omitted selection means all entries; explicit empty selection means no work.
	FString SODBPath;
	FString SelectionPath;
	FString RequestId;
	FString BatchId;
};

static bool ParseCompileWorkerArgs(FCompileWorkerArgs& OutArgs)
{
	const TCHAR* CmdLine = FCommandLine::Get();

	FParse::Value(CmdLine, TEXT("-OutputPath="),     OutArgs.OutputPath);
	FParse::Value(CmdLine, TEXT("-Name="),           OutArgs.AppName);
	FParse::Value(CmdLine, TEXT("-ExeFilename="),    OutArgs.ExeFilename);
	FParse::Value(CmdLine, TEXT("-Engine="),         OutArgs.EngineName);

	FString AppVersionStr;
	if (FParse::Value(CmdLine, TEXT("-AppVersion="), AppVersionStr))
	{
		OutArgs.AppVersion = FCString::Strtoui64(*AppVersionStr, nullptr, 10);
	}
	FString EngineVersionStr;
	if (FParse::Value(CmdLine, TEXT("-EngineVersion="), EngineVersionStr))
	{
		OutArgs.EngineVersion = FCString::Strtoui64(*EngineVersionStr, nullptr, 10);
	}

	FParse::Value(CmdLine, TEXT("-Plugin="),         OutArgs.PluginDLL);
	FParse::Value(CmdLine, TEXT("-AdapterFamily="),  OutArgs.AdapterFamily);
	FParse::Value(CmdLine, TEXT("-SharedSODBName="), OutArgs.SharedSODBName);
	FParse::Value(CmdLine, TEXT("-SODBPath="),       OutArgs.SODBPath);
	FParse::Value(CmdLine, TEXT("-SelectionPath="), OutArgs.SelectionPath);
	FParse::Value(CmdLine, TEXT("-RequestId="), OutArgs.RequestId);
	FParse::Value(CmdLine, TEXT("-BatchId="), OutArgs.BatchId);
	if (OutArgs.RequestId.IsEmpty())
	{
		OutArgs.RequestId = OutArgs.OutputPath;
	}
	if (OutArgs.BatchId.IsEmpty())
	{
		OutArgs.BatchId = OutArgs.OutputPath;
	}

	FString AbiStr;
	if (FParse::Value(CmdLine, TEXT("-ABI="), AbiStr))
	{
		OutArgs.ABI = FCString::Strtoui64(*AbiStr, nullptr, 10);
	}
	FString SharedSizeStr;
	if (FParse::Value(CmdLine, TEXT("-SharedSODBSize="), SharedSizeStr))
	{
		OutArgs.SharedSODBSize = FCString::Strtoui64(*SharedSizeStr, nullptr, 10);
	}

	if (OutArgs.OutputPath.IsEmpty())
	{
		UE_LOGF(LogASDTool, Error, "compileworker requires -OutputPath=<path>");
		return false;
	}

	const bool bShared = !OutArgs.SharedSODBName.IsEmpty();
	const bool bFile   = !OutArgs.SODBPath.IsEmpty();
	if (bShared == bFile)
	{
		UE_LOGF(LogASDTool, Error,
			"compileworker requires exactly one of -SharedSODBName=<guid> (+ -SharedSODBSize) or -SODBPath=<path>");
		return false;
	}
	if (bShared && !OutArgs.SelectionPath.IsEmpty())
	{
		UE_LOGF(LogASDTool, Error, "compileworker shared mode does not accept -SelectionPath");
		return false;
	}
	if (bShared && OutArgs.SharedSODBSize == 0)
	{
		UE_LOGF(LogASDTool, Error, "compileworker shared mode requires -SharedSODBSize=<bytes>");
		return false;
	}
	return true;
}

// Build the Job + AppDesc the kernel needs from the parsed flags.
static void MakeJobAndAppDesc(const FCompileWorkerArgs& Args,
	ASDCore::FASDCompileJobItem& OutJob, ASDCore::FApplicationDesc& OutAppDesc)
{
	OutJob.AdapterFamily = Args.AdapterFamily;
	OutJob.ABI           = Args.ABI;
	OutJob.PluginDLL     = Args.PluginDLL;
	OutJob.SODBPath      = Args.SODBPath;   // empty in shared mode
	OutJob.OutputPath    = Args.OutputPath;

	OutAppDesc.AppName     = Args.AppName;
	OutAppDesc.ExeFilename = Args.ExeFilename;
	OutAppDesc.AppVersion  = Args.AppVersion;
	OutAppDesc.EngineName  = Args.EngineName;
	OutAppDesc.EngineVersion = Args.EngineVersion;
}

// Reports are authoritative; .err remains a human-readable diagnostic for older hosts.
static void SetFatal(FCompileReport& Report, const TCHAR* Stage, const FString& Error)
{
	Report.bFatal = true;
	Report.FatalStage = Stage;
	Report.Error = Error;
}

static bool ResolveWorkerSelection(const FCompileWorkerArgs& Args,
	const TArray<FSODBEntry>& Entries, TArray<int32>& OutIndices, FString& OutError)
{
	FCompileRequest Request;
	if (!Args.SelectionPath.IsEmpty())
	{
		FString Json;
		if (!FFileHelper::LoadFileToString(Json, *Args.SelectionPath))
		{
			OutError = FString::Printf(TEXT("Failed to read selection: %s"), *Args.SelectionPath);
			return false;
		}
		if (!ParseCompileRequest(Json, Request, OutError))
		{
			return false;
		}
		if (Request.RequestId != Args.RequestId || Request.BatchId != Args.BatchId)
		{
			OutError = TEXT("Selection request/batch identity does not match worker arguments");
			return false;
		}
	}
	return ResolveCompileSelection(Entries, Args.SelectionPath.IsEmpty() ? nullptr : &Request, OutIndices, OutError);
}

static void RunSharedMode(const FCompileWorkerArgs& Args,
	const ASDCore::FASDCompileJobItem& Job, const ASDCore::FApplicationDesc& AppDesc, FCompileReport& Report,
	TArray<FString>& OutSucceededKeys)
{
	FPlatformMemory::FSharedMemoryRegion* Region = FPlatformMemory::MapNamedSharedMemoryRegion(
		Args.SharedSODBName, false,
		FPlatformMemory::ESharedMemoryAccess::Read | FPlatformMemory::ESharedMemoryAccess::Write,
		(SIZE_T)Args.SharedSODBSize);
	if (!Region)
	{
		SetFatal(Report, TEXT("shared_input"), TEXT("Failed to map shared SODB region"));
		return;
	}
	ON_SCOPE_EXIT
	{
		FPlatformMemory::UnmapNamedSharedMemoryRegion(Region);
	};
	FSODBSharedView SharedView;
	if (!SharedView.Open(Region->GetAddress(), Region->GetSize()))
	{
		SetFatal(Report, TEXT("shared_input"), TEXT("Shared SODB header validation failed"));
		return;
	}
	FSharedViewItemSource Source(SharedView);
	FString Error;
	RunCompileLoop(Source, Job, AppDesc, Args.OutputPath,
		[&Report, &Source, &SharedView, &OutSucceededKeys](int32 SourceIndex, HRESULT Hr, ECompileOutcome Outcome)
		{
			++Report.NumRequested;
			Report.AddOutcome(Source.GetCurrentKey(), (int32)Hr, Outcome);
			if (Outcome == ECompileOutcome::Succeeded)
			{
				OutSucceededKeys.Add(GroupKeyToString(Source.GetCurrentKey()));
				SharedView.IncrementCompiled();
			}
			else if (Outcome == ECompileOutcome::SkippedUnsupported)
			{
				SharedView.IncrementSkippedUnsupported();
			}
			else
			{
				SharedView.IncrementFailed();
			}
		}, false, Error);
	if (!Error.IsEmpty())
	{
		SetFatal(Report, TEXT("compiler_setup"), Error);
	}
}

static void RunFileMode(const FCompileWorkerArgs& Args,
	const ASDCore::FASDCompileJobItem& Job, const ASDCore::FApplicationDesc& AppDesc, FCompileReport& Report,
	TArray<FString>& OutSucceededKeys)
{
	TArray<FSODBEntry> Entries;
	if (!ReadSODBEntries(Args.SODBPath, Entries))
	{
		SetFatal(Report, TEXT("sodb_input"), FString::Printf(TEXT("Failed to read SODB: %s"), *Args.SODBPath));
		return;
	}
	TArray<int32> Indices;
	FString Error;
	if (!ResolveWorkerSelection(Args, Entries, Indices, Error))
	{
		SetFatal(Report, TEXT("selection"), Error);
		return;
	}
	Report.NumRequested = Indices.Num();
	if (Indices.IsEmpty())
	{
		return;
	}
	FArrayItemSource Source(Entries, Indices);
	RunCompileLoop(Source, Job, AppDesc, Args.OutputPath,
		[&Report, &Entries, &OutSucceededKeys](int32 Index, HRESULT Hr, ECompileOutcome Outcome)
		{
			Report.AddOutcome(Entries[Index].Key, (int32)Hr, Outcome);
			if (Outcome == ECompileOutcome::Succeeded)
			{
				OutSucceededKeys.Add(GroupKeyToString(Entries[Index].Key));
			}
		}, false, Error);
	if (!Error.IsEmpty())
	{
		SetFatal(Report, TEXT("compiler_setup"), Error);
	}
}

// A worker that compiled no successful entries may not have produced a file at all.
// Materialize a real empty schema, never a zero-byte placeholder, before finalization.
static bool EnsureEmptyWorkerPSDB(const FCompileWorkerArgs& Args,
	const ASDCore::FASDCompileJobItem& Job, const ASDCore::FApplicationDesc& AppDesc, FString& OutError)
{
	// Some compiler targets leave only a SQLite header when every PSO is unsupported.
	// With no successful compiles, replacing an incomplete schema cannot discard a success.
	FPSDBMetadata ExistingMeta;
	if (FPaths::FileExists(Args.OutputPath) && ReadPSDBMetadata(Args.OutputPath, ExistingMeta))
	{
		return true;
	}
	FPSDBMetadata Meta;
	Meta.ExeFilename = AppDesc.ExeFilename;
	Meta.AppName = AppDesc.AppName;
	Meta.EngineName = AppDesc.EngineName;
	Meta.AppVersion = AppDesc.AppVersion;
	Meta.EngineVersion = AppDesc.EngineVersion;
	Meta.Abi = Job.ABI;
	Meta.Family = Job.AdapterFamily;
	if (!QueryApplicationProfileVersion(Job, AppDesc, Meta.AppProfileVersion, OutError, &Meta.CompilerVersion))
	{
		return false;
	}
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(Args.OutputPath), true);
	if (!WritePSDBEntries(Args.OutputPath, EPSDBBackend::Sql, Meta, {}))
	{
		OutError = TEXT("Failed to create empty worker PSDB");
		return false;
	}
	return true;
}

// Moves keys the compiler reported as succeeded, but whose object code is absent from the
// finalized shard, from successes to failures, so the report agrees with the shard and
// dispatchers can require shard entries == NumSucceeded.
static bool ReconcileShardWithReport(const FCompileWorkerArgs& Args, TConstArrayView<FString> SucceededKeys,
	FCompileReport& Report, FString& OutError)
{
	if (SucceededKeys.IsEmpty())
	{
		return true;
	}
	TArray<TArray<uint8>> ShardKeys;
	if (!ReadPSDBGroupKeys(Args.OutputPath, ShardKeys))
	{
		OutError = FString::Printf(TEXT("Cannot read group keys from worker PSDB: %s"), *Args.OutputPath);
		return false;
	}
	TSet<FString> ShardKeySet;
	ShardKeySet.Reserve(ShardKeys.Num());
	for (const TArray<uint8>& Key : ShardKeys)
	{
		ShardKeySet.Add(GroupKeyToString(Key));
	}
	TArray<FString> MissingKeys;
	for (const FString& Key : SucceededKeys)
	{
		if (!ShardKeySet.Contains(Key))
		{
			MissingKeys.Add(Key);
		}
	}
	Report.NumSucceeded -= MissingKeys.Num();
	Report.AddMissingObjectCode(MissingKeys, TEXT("Worker"), Args.AdapterFamily, Args.ABI);
	return true;
}

int32 CompileWorker()
{
	FCompileWorkerArgs Args;
	const bool bArgsValid = ParseCompileWorkerArgs(Args);
	FCompileReport Report;
	Report.RequestId = Args.RequestId;
	Report.BatchId = Args.BatchId;
	if (!bArgsValid)
	{
		SetFatal(Report, TEXT("arguments"), TEXT("Invalid compileworker arguments"));
	}
	else
	{
		ASDCore::FASDCompileJobItem Job;
		ASDCore::FApplicationDesc AppDesc;
		MakeJobAndAppDesc(Args, Job, AppDesc);
		TArray<FString> SucceededKeys;
		if (Args.SharedSODBName.IsEmpty())
		{
			RunFileMode(Args, Job, AppDesc, Report, SucceededKeys);
		}
		else
		{
			RunSharedMode(Args, Job, AppDesc, Report, SucceededKeys);
		}
		// RunCompileLoop has shut down the compiler and unloaded its DLL before this boundary.
		FString Error;
		if (!Report.bFatal && Report.NumSucceeded == 0 && !EnsureEmptyWorkerPSDB(Args, Job, AppDesc, Error))
		{
			SetFatal(Report, TEXT("empty_psdb"), Error);
		}
		if (!Report.bFatal && !FinalizeCompiledPSDB(Args.OutputPath, Error))
		{
			SetFatal(Report, TEXT("finalization"), Error);
		}
		if (!Report.bFatal && !ReconcileShardWithReport(Args, SucceededKeys, Report, Error))
		{
			SetFatal(Report, TEXT("shard_reconcile"), Error);
		}
		// UBA captures primary outputs in TArray<uint8> before invoking its validator.
		// Remove an oversized temporary shard even on a fatal path to avoid controller overflow.
		if (Args.SharedSODBName.IsEmpty() && IFileManager::Get().FileSize(*Args.OutputPath) >= MAX_int32)
		{
			IFileManager::Get().Delete(*Args.OutputPath, false, true);
			SetFatal(Report, TEXT("capture_size"), TEXT("Worker PSDB shard exceeds the <2GiB UBA transport limit"));
		}
	}
	if (Args.OutputPath.IsEmpty())
	{
		return 1;
	}
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(Args.OutputPath), true);
	if (Report.bFatal)
	{
		UE_LOGF(LogASDTool, Error, "compileworker %ls: %ls", *Report.FatalStage, *Report.Error);
		FFileHelper::SaveStringToFile(Report.Error, *(Args.OutputPath + TEXT(".err")));
	}
	if (!WriteCompileReport(Args.OutputPath + TEXT(".report.json"), Report))
	{
		UE_LOGF(LogASDTool, Error, "compileworker failed to write report for %ls", *Args.OutputPath);
		return 1;
	}
	return Report.bFatal ? 1 : 0;
}

} // namespace ASDTool
