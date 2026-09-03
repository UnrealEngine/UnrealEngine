// Copyright Epic Games, Inc. All Rights Reserved.

#include "Commands/ASDToolCommands.h"
#include "CompilerContext.h"        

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
//        one region and claim PSO indices atomically; progress + per-PSO failures go through the
//        shared counters (the coordinator polls and writes the .fail file).
//   * SODB file (-SODBPath): remote UBA worker. Compiles its whole shipped SODB; per-PSO failures
//        are written to <OutputPath>.fail so the dispatcher can map them back to global indices.
// Identity (-Name/-ExeFilename/-Engine) + target (-Plugin/-AdapterFamily/-ABI) come via flags.
// Silent on success; a fatal setup error writes a <OutputPath>.err sentinel and exits non-zero.
// Not user-facing; only invoked by the local (CompileLocal) and UBA (CompileUBA) dispatchers.

/** Claims PSO indices atomically from a FSODBSharedView and builds the per-PSO stream into owned
 *  scratch buffers. Worker shared-mode only -- the sole consumer of the shared-memory transport,
 *  so it lives here rather than in the kernel (which stays transport-agnostic). */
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

		Out.SourceIndex = Index;

		const uint8* KeyPtr  = nullptr;
		uint32       KeySize = 0;
		if (!SharedView.BuildStreamForCompile(Index, StreamScratch, InputElementsScratch,
				KeyPtr, KeySize, Out.Version))
		{
			// Malformed entry -- signal through empty StreamDesc; RunCompileLoop treats this
			// as E_INVALIDARG so the failure appears in the tally and .fail file.
			Out.GroupKey  = {};
			Out.StreamDesc = D3D12_PIPELINE_STATE_STREAM_DESC{};
			return true;
		}

		Out.GroupKey.pKey    = KeyPtr;
		Out.GroupKey.KeySize = KeySize;
		Out.StreamDesc.SizeInBytes                    = StreamScratch.Num();
		Out.StreamDesc.pPipelineStateSubobjectStream = StreamScratch.GetData();
		return true;
	}

private:
	FSODBSharedView&                 SharedView;
	TArray<uint8>                    StreamScratch;
	TArray<D3D12_INPUT_ELEMENT_DESC> InputElementsScratch;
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

	// File transport (remote UBA).
	FString SODBPath;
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

// Write a <OutputPath>.err sentinel so the dispatcher can surface a fatal setup error after the
// child exits non-zero. Best-effort -- silent on filesystem failures.
static void WriteErrSentinel(const FString& OutputPath, const FString& Msg)
{
	UE_LOGF(LogASDTool, Error, "%ls", *Msg);
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(OutputPath), true);
	FFileHelper::SaveStringToFile(Msg, *(OutputPath + TEXT(".err")));
}

//--------------------------------------------------------------------------------------------------
// Shared-region transport (local PerProcess) -- map the named region, claim PSO indices atomically,
// report progress/failures through the shared counters.
//--------------------------------------------------------------------------------------------------
static int32 RunSharedMode(const FCompileWorkerArgs& Args,
	const ASDCore::FASDCompileJobItem& Job, const ASDCore::FApplicationDesc& AppDesc)
{
	FPlatformMemory::FSharedMemoryRegion* Region = FPlatformMemory::MapNamedSharedMemoryRegion(
		Args.SharedSODBName, /*bCreate=*/false,
		FPlatformMemory::ESharedMemoryAccess::Read | FPlatformMemory::ESharedMemoryAccess::Write,
		(SIZE_T)Args.SharedSODBSize);
	if (!Region)
	{
		WriteErrSentinel(Args.OutputPath, FString::Printf(
			TEXT("Failed to map shared SODB region '%s' (%llu bytes)."),
			*Args.SharedSODBName, (unsigned long long)Args.SharedSODBSize));
		return 1;
	}
	ON_SCOPE_EXIT { FPlatformMemory::UnmapNamedSharedMemoryRegion(Region); };

	FSODBSharedView SharedView;
	if (!SharedView.Open(Region->GetAddress(), Region->GetSize()))
	{
		WriteErrSentinel(Args.OutputPath, TEXT("Failed to open shared SODB view (header validation failed)."));
		return 1;
	}

	FSharedViewItemSource Source(SharedView);
	FString CompileError;
	RunCompileLoop(Source, Job, AppDesc, Args.OutputPath,
		[&SharedView](int32 SourceIndex, HRESULT Hr, ECompileOutcome Outcome)
		{
			if (Outcome == ECompileOutcome::Succeeded)
			{
				SharedView.IncrementCompiled();
			}
			else if (Outcome == ECompileOutcome::SkippedUnsupported)
			{
				// Counted only. Recording these would let a large skip wave evict real
				// failures from the bounded shared record buffer.
				SharedView.IncrementSkippedUnsupported();
			}
			else
			{
				SharedView.IncrementFailed();
				SharedView.RecordFailure((uint32)SourceIndex, (int32)Hr);
			}
		},
		/*bDebug=*/false, CompileError);

	if (!CompileError.IsEmpty())
	{
		WriteErrSentinel(Args.OutputPath, FString::Printf(TEXT("Worker compiler setup failed: %ls"), *CompileError));
		return 1;
	}
	return 0;
}

//--------------------------------------------------------------------------------------------------
// File transport (remote UBA) -- read the shipped SODB, compile every entry, write per-PSO failures
// to <OutputPath>.fail (SODB-local indices; the dispatcher maps them back to global).
//--------------------------------------------------------------------------------------------------
static int32 RunFileMode(const FCompileWorkerArgs& Args,
	const ASDCore::FASDCompileJobItem& Job, const ASDCore::FApplicationDesc& AppDesc)
{
	TArray<FSODBEntry> SODBEntries;
	if (!ReadSODBEntries(Args.SODBPath, SODBEntries) || SODBEntries.IsEmpty())
	{
		WriteErrSentinel(Args.OutputPath, FString::Printf(
			TEXT("Failed to read SODB or no entries: %ls"), *Args.SODBPath));
		return 1;
	}

	TArray<int32> Indices;
	Indices.Reserve(SODBEntries.Num());
	for (int32 i = 0; i < SODBEntries.Num(); ++i)
	{
		Indices.Add(i);
	}

	FString FailContent;
	FArrayItemSource Source(SODBEntries, Indices);
	FString CompileError;
	RunCompileLoop(Source, Job, AppDesc, Args.OutputPath,
		[&FailContent](int32 SourceIndex, HRESULT Hr, ECompileOutcome Outcome)
		{
			if (Outcome != ECompileOutcome::Succeeded)
			{
				FailContent += FString::Printf(
					TEXT("index=%d hresult=0x%08X reason=%ls\n"),
					SourceIndex, (int32)Hr, CompileOutcomeToString(Outcome));
			}
		},
		/*bDebug=*/false, CompileError);

	if (!CompileError.IsEmpty())
	{
		WriteErrSentinel(Args.OutputPath, FString::Printf(TEXT("Worker compiler setup failed: %ls"), *CompileError));
		return 1;
	}

	if (!FailContent.IsEmpty())
	{
		const FString FailPath = Args.OutputPath + TEXT(".fail");
		if (!FFileHelper::SaveStringToFile(FailContent, *FailPath))
		{
			UE_LOGF(LogASDTool, Error, "CompileWorker: failed to write fail file '%ls' -- per-PSO failure data lost", *FailPath);
		}
	}
	return 0;
}

int32 CompileWorker()
{
	FCompileWorkerArgs Args;
	if (!ParseCompileWorkerArgs(Args))
	{
		return 1;
	}

	ASDCore::FASDCompileJobItem Job;
	ASDCore::FApplicationDesc   AppDesc;
	MakeJobAndAppDesc(Args, Job, AppDesc);

	return Args.SharedSODBName.IsEmpty()
		? RunFileMode(Args, Job, AppDesc)
		: RunSharedMode(Args, Job, AppDesc);
}

} // namespace ASDTool
