// Copyright Epic Games, Inc. All Rights Reserved.

#include "ASDToolCommands.h"

#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"

#include "SODBFile.h"
#include "ASDToolUtil.h"
#include "ASDSqlUtils.h"
#include "ASDD3D12Utils.h"
#include "ASDCompileJobList.h"

#include "Async/Async.h"
#include "Async/ParallelFor.h"

namespace ASDTool
{

//--------------------------------------------------------------------------------------------------
// Command-line arguments
//--------------------------------------------------------------------------------------------------

// Worker command-line args. 
struct FCompilePSDBsArgs
{
	FString JobListFile;
	int32   JobIndex        = INDEX_NONE;
	bool    bUseCompilerExe = false;
	bool    bNoCompress     = false;
	int32   NumThreads      = 0;   // 0 = auto (all hardware cores)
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


//--------------------------------------------------------------------------------------------------
// COM-object compilation
//--------------------------------------------------------------------------------------------------

/** Per-thread compiler context for COM path. Each thread gets its own DLL copy (separate heap)
 *  to eliminate cross-thread heap lock contention. */
struct FThreadCompilerContext
{
	FString TempDir;
	FString DllCopyPath;

	~FThreadCompilerContext()
	{
		for (auto& Pair : CachedFactories)
		{
			Pair.Value->Release();
		}
		CachedFactories.Empty();
		if (CompilerModule)
		{
			FreeLibrary(CompilerModule);
			CompilerModule = nullptr;
		}
		if (!DllCopyPath.IsEmpty() && FPaths::FileExists(DllCopyPath))
		{
			IFileManager::Get().Delete(*DllCopyPath);
		}
	}

	bool Initialize(const FString& OriginalDllPath, const FString& InTempDir)
	{
		TempDir = InTempDir;
		IFileManager::Get().MakeDirectory(*TempDir, true);

		DllCopyPath = TempDir / TEXT("D3D12StateObjectCompiler.dll");
		if (IFileManager::Get().Copy(*DllCopyPath, *OriginalDllPath) != COPY_OK)
		{
			UE_LOGF(LogASDTool, Error, "Failed to copy D3D12StateObjectCompiler.dll to: %ls", *DllCopyPath);
			return false;
		}

		CompilerModule = LoadLibrary(*DllCopyPath);
		if (!CompilerModule)
		{
			UE_LOGF(LogASDTool, Error, "Failed to load DLL copy from: %ls", *DllCopyPath);
			return false;
		}

		CreateFactoryFunc = reinterpret_cast<PFN_D3D12_COMPILER_CREATE_FACTORY>(
			reinterpret_cast<void*>(GetProcAddress(CompilerModule, "D3D12CompilerCreateFactory")));
		if (!CreateFactoryFunc)
		{
			UE_LOGF(LogASDTool, Error, "D3D12CompilerCreateFactory not found in DLL: %ls", *DllCopyPath);
			return false;
		}
		return true;
	}

	ID3D12CompilerFactory* GetOrCreateFactory(const FString& PluginDllPath)
	{
		if (ID3D12CompilerFactory** Found = CachedFactories.Find(PluginDllPath))
		{
			return *Found;
		}

		ID3D12CompilerFactory* Factory = nullptr;
		HRESULT hr = CreateFactoryFunc(*PluginDllPath, IID_PPV_ARGS(&Factory));
		if (FAILED(hr) || !Factory)
		{
			UE_LOGF(LogASDTool, Error, "D3D12CompilerCreateFactory failed for '%ls': 0x%08X", *PluginDllPath, hr);
			return nullptr;
		}
		CachedFactories.Add(PluginDllPath, Factory);
		return Factory;
	}

	ID3D12Compiler* CreateCompiler(const FString& PluginDllPath, const FString& FamilyName,
		uint64 ABIVersion, const FString& DestPSDBPath, const D3D12_APPLICATION_DESC& AppDesc,
		ID3D12CompilerCacheSession*& OutSession)
	{
		OutSession = nullptr;

		ID3D12CompilerFactory* Factory = GetOrCreateFactory(PluginDllPath);
		if (!Factory)
		{
			return nullptr;
		}

		UINT AdapterFamilyIndex = UINT_MAX;
		for (UINT i = 0; ; ++i)
		{
			D3D12_ADAPTER_FAMILY AdapterFamily = {};
			if (FAILED(Factory->EnumerateAdapterFamilies(i, &AdapterFamily)))
			{
				break;
			}
			if (FString(AdapterFamily.szAdapterFamily) == FamilyName)
			{
				AdapterFamilyIndex = i;
				break;
			}
		}

		if (AdapterFamilyIndex == UINT_MAX)
		{
			UE_LOGF(LogASDTool, Error, "Adapter family '%ls' not found in plugin '%ls'", *FamilyName, *PluginDllPath);
			return nullptr;
		}

		D3D12_COMPILER_DATABASE_PATH DbPath = {};
		DbPath.Types = D3D12_COMPILER_VALUE_TYPE_FLAGS_OBJECT_CODE | D3D12_COMPILER_VALUE_TYPE_FLAGS_METADATA;
		DbPath.pPath = *DestPSDBPath;

		D3D12_COMPILER_TARGET Target = {};
		Target.AdapterFamilyIndex = AdapterFamilyIndex;
		Target.ABIVersion         = ABIVersion;

		HRESULT hr = Factory->CreateCompilerCacheSession(&DbPath, 1, &Target, &AppDesc, IID_PPV_ARGS(&OutSession));
		if (FAILED(hr) || !OutSession)
		{
			UE_LOGF(LogASDTool, Error, "CreateCompilerCacheSession failed: 0x%08X", hr);
			return nullptr;
		}

		ID3D12Compiler* Compiler = nullptr;
		hr = Factory->CreateCompiler(OutSession, IID_PPV_ARGS(&Compiler));
		if (FAILED(hr) || !Compiler)
		{
			UE_LOGF(LogASDTool, Error, "CreateCompiler failed: 0x%08X", hr);
			OutSession->Release(); OutSession = nullptr;
			return nullptr;
		}
		return Compiler;
	}

private:
	HMODULE CompilerModule = nullptr;
	PFN_D3D12_COMPILER_CREATE_FACTORY CreateFactoryFunc = nullptr;
	TMap<FString, ID3D12CompilerFactory*> CachedFactories;
};

/** Per-thread compile loop. Pulls PSO indices from shared atomic queue until exhausted. */
static void CompileOnThread(
	FThreadCompilerContext& Ctx,
	const ASDCore::FASDCompileJobCommon& Common,
	const ASDCore::FASDCompileJobItem& Job,
	const TArray<FSODBEntry>& SODBEntries,
	const FString& DestPSDBPath,
	std::atomic<int32>& NextIndex,
	std::atomic<int32>& CompiledCount,
	std::atomic<int32>& FailedCount,
	std::atomic<int64>& TotalCompileCycles,
	FCriticalSection& CreateCompilerLock)
{
	D3D12_APPLICATION_DESC AppDesc = {};
	AppDesc.pExeFilename = *Common.ExeFilename;
	AppDesc.pName        = *Common.AppName;
	AppDesc.pEngineName  = *Common.EngineName;

	ID3D12CompilerCacheSession* Session  = nullptr;
	ID3D12Compiler*             Compiler = nullptr;
	{
		// Serialize CreateCompilerCacheSession -- amdxc64.dll is not thread-safe during init
		FScopeLock Lock(&CreateCompilerLock);
		Compiler = Ctx.CreateCompiler(Job.PluginDLL, Job.AdapterFamily, Job.ABI, DestPSDBPath, AppDesc, Session);
	}

	if (!Compiler)
	{
		int32 Total = SODBEntries.Num();
		while (NextIndex.fetch_add(1) < Total)
		{
			++FailedCount;
		}
		return;
	}

	int32 Index;
	while ((Index = NextIndex.fetch_add(1)) < SODBEntries.Num())
	{
		const FSODBEntry& Entry = SODBEntries[Index];

		D3D12_COMPILER_CACHE_GROUP_KEY GroupKey = {};
		GroupKey.pKey    = Entry.Key.GetData();
		GroupKey.KeySize = Entry.Key.Num();

		// All entries should have StreamData populated by ReadEntries (both compute and graphics).
		if (Entry.StreamData.IsEmpty())
		{
			++FailedCount;
			continue;
		}

		D3D12_PIPELINE_STATE_STREAM_DESC StreamDesc = Entry.GetDesc();

		int64 CompileStart  = FPlatformTime::Cycles64();
		HRESULT CompileHr   = Compiler->CompilePipelineState(&GroupKey, Entry.Version, &StreamDesc);
		int64 CompileCycles = FPlatformTime::Cycles64() - CompileStart;

		if (SUCCEEDED(CompileHr))
		{
			TotalCompileCycles.fetch_add(CompileCycles);
			int32 Count = ++CompiledCount;
			if (Count % 500 == 0)
			{
				UE_LOGF(LogASDTool, Display, "    Progress: %d / %d compiled", Count, SODBEntries.Num());
			}
		}
		else
		{
			++FailedCount;
		}
	}

	Compiler->Release();
	Session->Release();
}

/** Compile the job's SODB into a PSDB using N independent DLL instances (per-thread heap).
 *  Reads SODB entries, fans out across threads, merges the per-thread PSDBs into Job.OutputPath. */
static bool CompileWithCOM(
	const FCompilePSDBsArgs& Args,
	const ASDCore::FASDCompileJobCommon& Common,
	const ASDCore::FASDCompileJobItem& Job)
{
	UE_LOGF(LogASDTool, Display, "=== Compiling PSDB (COM): %ls | ABI %llu | %ls ===",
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

	const FString OriginalDllPath = FindAgilitySDKFile(TEXT("D3D12StateObjectCompiler.dll"));
	if (OriginalDllPath.IsEmpty())
	{
		UE_LOGF(LogASDTool, Error, "D3D12StateObjectCompiler.dll not found in AgilitySDK directories.");
		return false;
	}

	const int32 NumThreads   = (Args.NumThreads > 0) ? Args.NumThreads : FPlatformMisc::NumberOfCoresIncludingHyperthreads();
	const FString SODBName   = FPaths::GetBaseFilename(Job.OutputPath);
	const FString TempBaseDir = FPaths::GetPath(Job.OutputPath) / TEXT(".tmp");

	if (IFileManager::Get().DirectoryExists(*TempBaseDir))
	{
		IFileManager::Get().DeleteDirectory(*TempBaseDir, false, true);
	}

	UE_LOGF(LogASDTool, Display, "  Compiling %d PSOs across %d threads (per-thread DLL instances)...",
		SODBEntries.Num(), NumThreads);

	TArray<TUniquePtr<FThreadCompilerContext>> Contexts;
	TArray<FString> ThreadPSDBPaths;
	Contexts.Reserve(NumThreads);
	ThreadPSDBPaths.Reserve(NumThreads);

	for (int32 i = 0; i < NumThreads; ++i)
	{
		FString ThreadTempDir  = TempBaseDir / FString::Printf(TEXT("thread_%d"), i);
		FString ThreadPSDBPath = ThreadTempDir / (SODBName + TEXT(".psdb"));

		TUniquePtr<FThreadCompilerContext> Ctx = MakeUnique<FThreadCompilerContext>();
		if (!Ctx->Initialize(OriginalDllPath, ThreadTempDir))
		{
			UE_LOGF(LogASDTool, Error, "Failed to initialize thread compiler context %d -- aborting.", i);
			return false;
		}
		Contexts.Add(MoveTemp(Ctx));
		ThreadPSDBPaths.Add(MoveTemp(ThreadPSDBPath));
	}

	// std::atomic for fetch_add (old-value-returning increment); TAtomic doesn't expose it.
	std::atomic<int32> NextIndex{0};
	std::atomic<int32> CompiledCount{0};
	std::atomic<int32> FailedCount{0};
	std::atomic<int64> TotalCompileCycles{0};
	FCriticalSection   CreateCompilerLock;

	const double StartTime = FPlatformTime::Seconds();

	TArray<TFuture<void>> Futures;
	Futures.Reserve(NumThreads);
	for (int32 i = 0; i < NumThreads; ++i)
	{
		FThreadCompilerContext* Ctx           = Contexts[i].Get();
		FString                 ThreadPSDBPath = ThreadPSDBPaths[i];
		Futures.Add(Async(EAsyncExecution::Thread, [&, Ctx, ThreadPSDBPath]()
		{
			CompileOnThread(*Ctx, Common, Job, SODBEntries, ThreadPSDBPath,
				NextIndex, CompiledCount, FailedCount, TotalCompileCycles, CreateCompilerLock);
		}));
	}
	for (TFuture<void>& Future : Futures)
	{
		Future.Wait();
	}

	// Destroy contexts before merging -- ensures DLL has released file handles to per-thread PSDBs
	Contexts.Empty();

	const double ElapsedSeconds = FPlatformTime::Seconds() - StartTime;
	const int32  NumCompiled    = (int32)CompiledCount;
	const int32  NumFailed      = (int32)FailedCount;
	const double AvgMs          = (NumCompiled > 0) ? FPlatformTime::ToSeconds64((int64)TotalCompileCycles) / NumCompiled * 1000.0 : 0.0;

	UE_LOGF(LogASDTool, Display, "  COM compile done: %d compiled, %d failed, %.1f s | %d threads | avg %.1f ms/PSO",
		NumCompiled, NumFailed, ElapsedSeconds, NumThreads, AvgMs);

	TArray<FString> ExistingPSDBPaths;
	for (const FString& Path : ThreadPSDBPaths)
	{
		if (FPaths::FileExists(Path))
		{
			ExistingPSDBPaths.Add(Path);
		}
	}

	double MergeSeconds = 0.0;
	const bool bMergeSuccess = MergePSDBs(ExistingPSDBPaths, Job.OutputPath, MergeSeconds);

	if (bMergeSuccess)
	{
		IFileManager::Get().DeleteDirectory(*TempBaseDir, false, true);
	}
	else
	{
		UE_LOGF(LogASDTool, Warning, "  Merge failed -- per-thread PSDBs preserved in: %ls", *TempBaseDir);
	}

	// Per-PSO failures are expected (driver-specific, fall back to JIT at runtime); they don't
	// invalidate the PSDB. The job is only a failure if the merge failed or zero PSOs landed.
	return bMergeSuccess && NumCompiled > 0;
}


//--------------------------------------------------------------------------------------------------
// Usage / arg parsing (worker)
//--------------------------------------------------------------------------------------------------

static void PrintUsage()
{
	UE_LOGF(LogASDTool, Display, "compilepsdbs: compile a single job from a compile job list into a .psdb");
	UE_LOGF(LogASDTool, Display, "");
	UE_LOGF(LogASDTool, Display, "Worker command -- use setupcompilejobs to produce the job list first.");
	UE_LOGF(LogASDTool, Display, "");
	UE_LOGF(LogASDTool, Display, "Required flags:");
	UE_LOGF(LogASDTool, Display, "    -JobListFile=<path>       Path to the job list JSON produced by setupcompilejobs");
	UE_LOGF(LogASDTool, Display, "    -JobIndex=<n>             Index of the job to run");
	UE_LOGF(LogASDTool, Display, "");
	UE_LOGF(LogASDTool, Display, "Optional flags:");
	UE_LOGF(LogASDTool, Display, "    -UseCompilerExe           Use D3D12StateObjectCompiler.exe instead of direct COM compilation");
	UE_LOGF(LogASDTool, Display, "    -NoCompress               Do not compress the output PSDB (compression is on by default)");
	UE_LOGF(LogASDTool, Display, "    -Threads=<n>              Number of compiler threads for COM path (default: all hardware cores)");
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
		PrintUsage();
		return false;
	}

	OutArgs.bUseCompilerExe = FParse::Param(CmdLine, TEXT("UseCompilerExe"));
	OutArgs.bNoCompress     = FParse::Param(CmdLine, TEXT("NoCompress"));

	FString ThreadsStr;
	if (FParse::Value(CmdLine, TEXT("-Threads="), ThreadsStr))
	{
		OutArgs.NumThreads = FCString::Atoi(*ThreadsStr);
	}

	return true;
}


//--------------------------------------------------------------------------------------------------
// compilepsdbs -- entry point.
//
// Dumb worker. Loads the specified entry from a job list, compiles it via the EXE or COM path,
// optionally compresses the output in place, prints a short summary.
//--------------------------------------------------------------------------------------------------

int32 CompilePSDBs()
{
	const TCHAR* CmdLine = FCommandLine::Get();

	if (FParse::Param(CmdLine, TEXT("h")) || FParse::Param(CmdLine, TEXT("help")))
	{
		PrintUsage();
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
	UE_LOGF(LogASDTool, Display, "Compile path: %ls", Args.bUseCompilerExe ? TEXT("EXE") : TEXT("COM (direct)"));

	// Compile.
	const bool bCompileSuccess = Args.bUseCompilerExe
		? CompileWithExe(Common, Job)
		: CompileWithCOM(Args, Common, Job);

	// Compress the single output file in place. Default is ON; -NoCompress skips it for local
	// debugging.
	const bool bShouldCompress = bCompileSuccess && !Args.bNoCompress;
	bool bCompressSuccess = true;
	if (bShouldCompress)
	{
		bCompressSuccess = CompressFile(Job.OutputPath, PSDB_COMPRESSED_MAGIC);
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
