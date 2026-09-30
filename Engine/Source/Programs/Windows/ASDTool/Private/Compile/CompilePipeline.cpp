// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompilePipeline.h"
#include "Compile/CompilerContext.h"

#include <atomic>
#include "Commands/ASDToolCommands.h"

#include "Setup/ASDCompileJobList.h"
#include "Setup/CompileInputs.h"
#include "DDCCacheKey.h"
#include "ASDFiles/PSDBFile.h"
#include "ASDFiles/SODBFile.h"
#include "Utils/ASDToolUtil.h"
#include "ASDCompression.h"
#include "ASDPSDBManifest.h"
#include "ASDUtils.h"
#include "DistributedBuildControllerInterface.h"

#include "Async/Async.h"
#include "Async/ParallelFor.h"
#include "Tasks/Pipe.h"
#include "Tasks/Task.h"
#include "Containers/SharedString.h"
#include "HAL/PlatformTime.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"
#include "HAL/CriticalSection.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

// DDC headers for the cache phases.
#include "DerivedDataCache.h"
#include "DerivedDataCacheKey.h"
#include "DerivedDataCachePolicy.h"
#include "DerivedDataCacheRecord.h"
#include "DerivedDataRequestOwner.h"
#include "DerivedDataRequestTypes.h"
#include "DerivedDataValueId.h"

namespace ASDTool
{

static std::atomic<bool> GProfileVersionMismatch = false;

void MarkCompileReportFatal(FCompileReport& Report, const FString& Stage, const FString& Error)
{
	Report.bFatal = true;
	Report.FatalStage = Stage;
	if (!Report.Error.IsEmpty())
	{
		Report.Error += TEXT("; ");
	}
	Report.Error += Error;
}

void ReportProfileVersionMismatch(uint64 ShardVersion, uint64 ExpectedVersion, const FString& ShardPath)
{
	UE_LOGF(LogASDTool, Error,
		"Application profile version mismatch in shard '%ls': shard=%llu, host=%llu. "
		"The shard was compiled against a different profile and cannot be merged.",
		*ShardPath, (unsigned long long)ShardVersion, (unsigned long long)ExpectedVersion);
	GProfileVersionMismatch.store(true, std::memory_order_relaxed);
}

bool HasProfileVersionMismatch()
{
	// All compile tasks have joined before this is queried, so the task graph supplies the
	// ordering; relaxed atomics are sufficient for this run-level failure latch.
	return GProfileVersionMismatch.load(std::memory_order_relaxed);
}


using ASDCore::FASDCompileJobList;
using ASDCore::FASDCompileJobItem;
using ASDCore::FApplicationDesc;

// ================================================================================================
// Parse helpers
// ================================================================================================

bool ParseCompileBackend(const FString& Text, ECompileBackend& OutBackend)
{
	if (Text.Equals(TEXT("InProcess"), ESearchCase::IgnoreCase))
	{
		OutBackend = ECompileBackend::InProcess;
		return true;
	}
	if (Text.Equals(TEXT("Exe"), ESearchCase::IgnoreCase))
	{
		OutBackend = ECompileBackend::Exe;
		return true;
	}
	return false;
}

const TCHAR* DispatchModeToString(EDispatchMode Mode)
{
	switch (Mode)
	{
	case EDispatchMode::Local: return TEXT("Local");
	case EDispatchMode::UBA:   return TEXT("UBA");
	default:                   return TEXT("Unknown");
	}
}

// ================================================================================================
// Cross-job pipeline (UE::Tasks).
//
// Phase A starts overlapping DDC existence queries. Each job dispatches its miss compile
// when its query completes. Bulk hit downloads wait until all existence queries finish
// so they do not compete for the same DDC HTTP connections.
// Phase B: fetch hits alongside compilation -> merge and serialize -> compress -> write.
// DDC waiters poll on dedicated threads; UBA signals task dependencies from completion callbacks.
// Merge waits for fetch and compile, and submits DDC puts without waiting for them.
// Drain waits through WriteTask, then waits for DDC puts before publishing the manifest.
// ================================================================================================

/** Per-job cache keys and compile indices, populated during planning and existence checks. */
struct FCompilePlan
{
	// Hit-only cache keys for LaunchFetch.
	TArray<UE::DerivedData::FCacheKey>              CachedKeys;
	// 8-byte SODB key -> cache key for the misses. Lets us recover the cache key for any
	// compiled entry by looking up its GroupKey prefix when building DDC puts.
	TMap<TArray<uint8>, UE::DerivedData::FCacheKey> MissSodbKeyToCacheKey;
	// Indices into the shared SODB entry array of the entries to compile (the misses).
	TArray<int32>                                   IndicesToCompile;
	int32 NumTotalPSOs  = 0;
	int32 NumHits       = 0;
	int32 NumMisses     = 0;
	bool  bCacheEnabled = false;
};

/** Updated by potentially concurrent DDC callbacks; read after PutOwner.Wait(). */
struct FDDCPutStats
{
	std::atomic<int32> Requested{0};
	std::atomic<int32> Succeeded{0};
	std::atomic<int32> Failed{0}; // Includes canceled requests.
	std::atomic<int32> Skipped{0}; // Compiled entries not put (mismatched arrays or unmappable key).
};

/** All state for one in-flight job. Heap-allocated; its address must stay stable for the task
 *  and DDC-callback captures. */
struct FJobState
{
	const FASDCompileJobItem* Job = nullptr;
	int32 JobIndex = INDEX_NONE;

	// Shared SODB entries. This strong ref pins the (path-keyed, shared across jobs) array while
	// the job is in flight; released at the end of the merge task.
	TSharedPtr<const TArray<FSODBEntry>> SODBEntries;

	// Full 0..N-1 UBA split for this SODBPath, shared across adapter jobs. Null when not UBA.
	const FSharedSODBSplit* SharedSplit = nullptr;

	FCompilePlan  Plan;
	FPSDBMetadata Metadata;
	TArray64<uint8> SerializedPSDB;
	TArray64<uint8> CompressedPSDB;
	FString UbaTempDir;

	// Merge consumes the decoded cache hits and compile result after both tasks complete.
	UE::Tasks::TTask<TArray<FPSDBEntry>> FetchTask;
	UE::Tasks::TTask<FCompileDispatchResult> CompileTask;

	// Phase A exists: ExistsTask completes when hits/misses are split and CompileTask launched.
	// The FRequestOwner lives on the waiter thread (same shape as LaunchFetch), not here.
	UE::Tasks::FTask ExistsTask;
	TArray<UE::DerivedData::FCacheKey> ExistsKeys;
	TArray<uint8> ExistsIsHit;
	double ExistsQueryStart = 0.0;
	double ExistsKeySeconds = 0.0;
	bool bExistsCacheMissing = false;

	// Timestamp task launched when compile is dispatched (after exists). CompileSeconds is
	// dispatch -> compile complete, not inflated by DDC exists. Merge prerequisites this + FetchTimed.
	UE::Tasks::FTask CompileTimed;

	// Completion is stable before scheduling starts, even while downstream tasks are created.
	UE::Tasks::FTaskEvent Complete{ UE_SOURCE_LOCATION };

	// Graph nodes built in ScheduleJobFinalization (Phase B).
	UE::Tasks::FTask MergeTask;
	UE::Tasks::FTask CompressTask;
	UE::Tasks::FTask WriteTask;

	// Results / stats for the end-of-run summary.
	FDDCPutStats PutStats;
	bool   bProfileOk   = false;
	bool   bPlanOk      = false;
	bool   bSerializeOk = false;
	bool   bCompressOk  = false;
	bool   bWriteOk     = false;
	bool   bPartial     = false; // Deterministic omissions are accepted; transient or unaccounted gaps are not.
	bool   bIdentityOk  = false;
	FIoHash SODBId;
	FIoHash PSDBId;
	int64   PSDBSize    = 0;
	FIoHash ArtifactId;
	int64   ArtifactSize = 0;
	FString PublishedPath;         // Staged PSDBData/<PublishFolderId>/<Name> location; empty until staged.
	int32  NumCompiled  = 0;
	FCompileReport Report;
	bool   bValidateCompileReport = true;
	int32  NumDecoded   = 0;       // Successfully decoded cache entries.
	int32  NumWritten   = 0;
	int32  NumTransientFailed = 0; // CompilerFailure outcomes with transient HRESULTs.
	int32  NumDeterministicOmitted = 0; // MalformedInput and non-transient CompilerFailure; unsupported counted separately.
	double SubmitTime     = 0.0;   // compile dispatch origin (after exists)
	double FetchSeconds   = 0.0;   // LaunchFetch kick -> fetch complete (wall)
	double CompileSeconds = 0.0;   // dispatch -> compile complete (wall, includes dispatcher queue time)
	double MergeSeconds    = 0.0;  // in-memory SQLite serialize
	double CompressSeconds = 0.0;  // Kraken only; 0 when -NoCompress
	double WriteSeconds    = 0.0;  // disk write + hash of the published file
};

// ================================================================================================
// Step 0 -- Read every SODB up front (shared, immutable snapshots).
// ================================================================================================

/** Read each unique SODB once. Jobs share immutable snapshots held for the whole run.
 *  A failed read maps to null and its jobs fail at plan time. */
static TMap<FString, TSharedPtr<const TArray<FSODBEntry>>> ReadAllSODBs(
	const FASDCompileJobList& JobList,
	TMap<FString, FIoHash>& OutSODBIds)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ReadAllSODBs);
	TMap<FString, TSharedPtr<const TArray<FSODBEntry>>> Cache;
	for (const FASDCompileJobItem& Job : JobList.Jobs)
	{
		if (Cache.Contains(Job.SODBPath))
		{
			continue;
		}

		TSharedPtr<TArray<FSODBEntry>> Entries = MakeShared<TArray<FSODBEntry>>();
		if (ReadSODBEntries(Job.SODBPath, *Entries))
		{
			FIoHash SODBId;
			int64 SODBSize = 0;
			if (!ASDCore::HashFileContents(Job.SODBPath, SODBId, SODBSize))
			{
				UE_LOGF(LogASDTool, Error, "Failed to hash SODB: %ls", *Job.SODBPath);
				Cache.Add(Job.SODBPath, nullptr);
				continue;
			}

			OutSODBIds.Add(Job.SODBPath, SODBId);
			Cache.Add(Job.SODBPath, Entries);
		}
		else
		{
			UE_LOGF(LogASDTool, Error, "Failed to read SODB entries from: %ls", *Job.SODBPath);
			Cache.Add(Job.SODBPath, nullptr);
		}
	}
	return Cache;
}

struct FVerifiedCompileInputs
{
	TMap<FString, TSharedPtr<const TArray<FSODBEntry>>> SODBCache;
	TMap<FString, FIoHash> SODBIds;
	TArray<uint64> AppProfileVersions;
};

static bool VerifyCompileJobInputs(
	const FASDCompileJobList& JobList,
	FVerifiedCompileInputs& OutVerifiedInputs)
{
	OutVerifiedInputs.SODBCache = ReadAllSODBs(JobList, OutVerifiedInputs.SODBIds);
	OutVerifiedInputs.AppProfileVersions.SetNum(JobList.Jobs.Num());

	const FString CompilerDll = FindAgilitySDKFile(TEXT("D3D12StateObjectCompiler.dll"));
	FIoHash CompilerDllHash;
	int64 CompilerDllSize = 0;
	if (CompilerDll.IsEmpty() || !ASDCore::HashFileContents(CompilerDll, CompilerDllHash, CompilerDllSize))
	{
		UE_LOGF(LogASDTool, Error,
			"CompilePSDBs: could not resolve or hash D3D12StateObjectCompiler.dll at '%ls'",
			*CompilerDll);
		return false;
	}

	TMap<FString, FIoHash> PluginDllHashes;
	TMap<FString, uint64> ProfileVersions;
	for (int32 JobIndex = 0; JobIndex < JobList.Jobs.Num(); ++JobIndex)
	{
		const FASDCompileJobItem& Job = JobList.Jobs[JobIndex];
		const FIoHash* ActualSODBId = OutVerifiedInputs.SODBIds.Find(Job.SODBPath);
		const TSharedPtr<const TArray<FSODBEntry>>* SODBEntries = OutVerifiedInputs.SODBCache.Find(Job.SODBPath);
		if (ActualSODBId == nullptr || SODBEntries == nullptr || !SODBEntries->IsValid())
		{
			const FString ExpectedSODBId = LexToString(Job.SODBId);
			UE_LOGF(LogASDTool, Error,
				"CompilePSDBs: SODB identity unavailable for job %d (%ls abi %llu) at '%ls': expected %ls",
				JobIndex, *Job.AdapterFamily, Job.ABI, *Job.SODBPath, *ExpectedSODBId);
			return false;
		}
		if (*ActualSODBId != Job.SODBId)
		{
			const FString ExpectedSODBId = LexToString(Job.SODBId);
			const FString ActualSODBIdString = LexToString(*ActualSODBId);
			UE_LOGF(LogASDTool, Error,
				"CompilePSDBs: SODB identity mismatch for job %d (%ls abi %llu) at '%ls': expected %ls, actual %ls",
				JobIndex, *Job.AdapterFamily, Job.ABI, *Job.SODBPath, *ExpectedSODBId, *ActualSODBIdString);
			return false;
		}

		FIoHash PluginDllHash;
		if (const FIoHash* CachedHash = PluginDllHashes.Find(Job.PluginDLL))
		{
			PluginDllHash = *CachedHash;
		}
		else
		{
			int64 PluginDllSize = 0;
			if (Job.PluginDLL.IsEmpty() || !ASDCore::HashFileContents(Job.PluginDLL, PluginDllHash, PluginDllSize))
			{
				const FString ExpectedPluginHash = LexToString(Job.PluginDllHash);
				UE_LOGF(LogASDTool, Error,
					"CompilePSDBs: could not hash plugin DLL for job %d (%ls abi %llu, SODB '%ls') at '%ls'; expected %ls",
					JobIndex, *Job.AdapterFamily, Job.ABI, *Job.SODBName, *Job.PluginDLL, *ExpectedPluginHash);
				return false;
			}
			PluginDllHashes.Add(Job.PluginDLL, PluginDllHash);
		}
		if (PluginDllHash != Job.PluginDllHash)
		{
			const FString ExpectedPluginHash = LexToString(Job.PluginDllHash);
			const FString ActualPluginHash = LexToString(PluginDllHash);
			UE_LOGF(LogASDTool, Error,
				"CompilePSDBs: plugin DLL identity mismatch for job %d (%ls abi %llu, SODB '%ls') at '%ls': expected %ls, actual %ls",
				JobIndex, *Job.AdapterFamily, Job.ABI, *Job.SODBName, *Job.PluginDLL, *ExpectedPluginHash, *ActualPluginHash);
			return false;
		}

		if (CompilerDllHash != Job.CompilerDllHash)
		{
			const FString ExpectedCompilerHash = LexToString(Job.CompilerDllHash);
			const FString ActualCompilerHash = LexToString(CompilerDllHash);
			UE_LOGF(LogASDTool, Error,
				"CompilePSDBs: compiler DLL identity mismatch for job %d (%ls abi %llu, SODB '%ls') at '%ls': expected %ls, actual %ls",
				JobIndex, *Job.AdapterFamily, Job.ABI, *Job.SODBName, *CompilerDll, *ExpectedCompilerHash, *ActualCompilerHash);
			return false;
		}

		const FString ProfileKey = Job.PluginDLL + TEXT("|") + Job.AdapterFamily + TEXT("|") + LexToString(Job.ABI);
		uint64 ActualProfileVersion = 0;
		if (const uint64* CachedVersion = ProfileVersions.Find(ProfileKey))
		{
			ActualProfileVersion = *CachedVersion;
		}
		else
		{
			FString ProfileError;
			if (!QueryApplicationProfileVersion(Job, JobList.AppDesc, ActualProfileVersion, ProfileError))
			{
				UE_LOGF(LogASDTool, Error,
					"CompilePSDBs: application profile query failed for job %d (%ls abi %llu, SODB '%ls'): %ls",
					JobIndex, *Job.AdapterFamily, Job.ABI, *Job.SODBName, *ProfileError);
				return false;
			}
			ProfileVersions.Add(ProfileKey, ActualProfileVersion);
		}

		if (ActualProfileVersion != Job.AppProfileVersion)
		{
			UE_LOGF(LogASDTool, Error,
				"CompilePSDBs: application profile version mismatch for job %d (%ls abi %llu, SODB '%ls'): expected %llu, actual %llu",
				JobIndex, *Job.AdapterFamily, Job.ABI, *Job.SODBName,
				static_cast<unsigned long long>(Job.AppProfileVersion),
				static_cast<unsigned long long>(ActualProfileVersion));
			return false;
		}
		OutVerifiedInputs.AppProfileVersions[JobIndex] = ActualProfileVersion;
	}
	return true;
}

// ================================================================================================
// Step 1 -- Plan: compute DDC keys on the shared SODB entries, existence check, split
// hits/misses. Entries are never copied -- everything downstream works on indices.
// ================================================================================================

static void ComputeCacheKeysParallel(
	const TArray<FSODBEntry>&            SODBEntries,
	const FIoHash&                       GlobalInputHash,
	TArray<UE::DerivedData::FCacheKey>&  OutKeys)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ComputeCacheKeysParallel);
	OutKeys.SetNum(SODBEntries.Num());
	ParallelFor(SODBEntries.Num(), [&](int32 i)
	{
		OutKeys[i] = ComposePSODecCacheKey(GlobalInputHash, SODBEntries[i]);
	});
}

/** Query key existence without downloading data. A dedicated waiter polls completion and
 *  requests cancellation after five minutes, then drains callbacks before signaling completion.
 *  Unresolved keys become misses; a missing cache falls back to a full compile. */
static void KickExistenceCheck(FJobState& S, UE::Tasks::FTaskEvent ExistsDone)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(DDC_ExistsKick);
	using namespace UE::DerivedData;

	S.ExistsIsHit.SetNumZeroed(S.ExistsKeys.Num());
	S.Plan.NumHits = 0;
	S.bExistsCacheMissing = false;

	if (S.ExistsKeys.IsEmpty())
	{
		ExistsDone.Trigger();
		return;
	}

	ICache* Cache = TryGetCache();
	if (!Cache)
	{
		UE_LOGF(LogASDTool, Warning, "DDC: cache not available, skipping cache lookups");
		S.bExistsCacheMissing = true;
		ExistsDone.Trigger();
		return;
	}

	static const UE::FSharedString RequestName(TEXTVIEW("ASDPSDB.Exists"));

	TArray<FCacheGetRequest> Requests;
	Requests.Reserve(S.ExistsKeys.Num());
	for (int32 i = 0; i < S.ExistsKeys.Num(); ++i)
	{
		FCacheGetRequest R;
		R.Name     = RequestName;
		R.Key      = S.ExistsKeys[i];
		R.Policy   = FCacheRecordPolicy(ECachePolicy::Query | ECachePolicy::SkipData | ECachePolicy::SkipMeta);
		R.UserData = (uint64)i;
		Requests.Add(MoveTemp(R));
	}

	TUniquePtr<FRequestOwner> Owner = MakeUnique<FRequestOwner>(EPriority::Normal);
	Cache->Get(Requests, *Owner, [&S](FCacheGetResponse&& Response)
	{
		const int32 i = (int32)Response.UserData;
		if (Response.Status == EStatus::Ok)
		{
			S.ExistsIsHit[i] = 1;
		}
	});

	// Signal completion only after callbacks finish. Unresolved keys remain misses.
	constexpr double ExistsTimeoutSec = 5.0 * 60.0;
	const int32 NumKeys = Requests.Num();
	Async(EAsyncExecution::Thread, [Owner = MoveTemp(Owner), ExistsDone, ExistsTimeoutSec, NumKeys]() mutable
	{
		ON_SCOPE_EXIT { ExistsDone.Trigger(); };
		TRACE_CPUPROFILER_EVENT_SCOPE(DDC_ExistsWait);
		const double Deadline = FPlatformTime::Seconds() + ExistsTimeoutSec;
		while (!Owner->Poll() && FPlatformTime::Seconds() < Deadline)
		{
			FPlatformProcess::Sleep(0.1f);
		}
		if (!Owner->Poll())
		{
			UE_LOGF(LogASDTool, Error,
				"DDC exists timed out after %.0f s -- cancelling, treating unresolved keys as misses (%d key(s))",
				ExistsTimeoutSec, NumKeys);
			Owner->Cancel();
			Owner->Wait();
		}
	});
}

/** Compute keys for the later existence query, or mark every entry as a miss without DDC.
 *  The shared SODB entries remain immutable. */
static bool PlanCompileJob(
	const FASDCompileJobItem&   Job,
	const TArray<FSODBEntry>&   SODBEntries,
	bool                        bUseDDCCache,
	uint64                      AppProfileVersion,
	FCompilePlan&               OutPlan,
	TArray<UE::DerivedData::FCacheKey>& OutExistsKeys,
	double&                     OutKeySeconds)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(PlanCompileJob);
	if (SODBEntries.IsEmpty())
	{
		UE_LOGF(LogASDTool, Error, "  No SODB entries available for: %ls", *Job.SODBName);
		return false;
	}

	OutPlan.NumTotalPSOs = SODBEntries.Num();
	OutPlan.NumMisses    = SODBEntries.Num();

	// DDC caching is opt-in via Config.bUseDDCCache (compile-time knob, not part of the job list).
	if (bUseDDCCache)
	{
		// The host initializes the cache module before any asynchronous planning.
		OutPlan.bCacheEnabled = true;
	}

	FIoHash GlobalInputHash;
	if (OutPlan.bCacheEnabled)
	{
		GlobalInputHash = ComputeGlobalInputHash(Job, AppProfileVersion);
		if (GlobalInputHash.IsZero())
		{
			UE_LOGF(LogASDTool, Warning,
				"  DDC: global input hash unavailable, falling back to full compile (no cache)");
			OutPlan.bCacheEnabled = false;
		}
	}

	if (!OutPlan.bCacheEnabled)
	{
		// Everything is a miss.
		OutPlan.IndicesToCompile.Reserve(SODBEntries.Num());
		for (int32 i = 0; i < SODBEntries.Num(); ++i)
		{
			OutPlan.IndicesToCompile.Add(i);
		}
		return true;
	}

	const double CachePhase0Start = FPlatformTime::Seconds();
	ComputeCacheKeysParallel(SODBEntries, GlobalInputHash, OutExistsKeys);
	OutKeySeconds = FPlatformTime::Seconds() - CachePhase0Start;
	return true;
}

/** After exists callbacks: split hits/misses into CachedKeys / IndicesToCompile. */
static void FinishExistenceCheck(
	FJobState& S,
	double KeySeconds,
	double QuerySeconds)
{
	FCompilePlan& Plan = S.Plan;
	const TArray<FSODBEntry>& SODBEntries = *S.SODBEntries;

	if (S.bExistsCacheMissing)
	{
		Plan.bCacheEnabled = false;
		Plan.NumHits = 0;
		Plan.NumMisses = SODBEntries.Num();
		Plan.CachedKeys.Empty();
		Plan.IndicesToCompile.Reserve(SODBEntries.Num());
		for (int32 i = 0; i < SODBEntries.Num(); ++i)
		{
			Plan.IndicesToCompile.Add(i);
		}
		UE_LOGF(LogASDTool, Display,
			"  DDC: cache unavailable -- compiling all %d PSO(s)", SODBEntries.Num());
		return;
	}

	Plan.NumHits = 0;
	for (uint8 b : S.ExistsIsHit)
	{
		Plan.NumHits += b ? 1 : 0;
	}
	Plan.NumMisses = SODBEntries.Num() - Plan.NumHits;
	UE_LOGF(LogASDTool, Display,
		"  DDC: %d / %d cache hits (%.1f%%) -- keys %.2fs, query %.2fs",
		Plan.NumHits, SODBEntries.Num(),
		SODBEntries.Num() > 0 ? (100.0 * Plan.NumHits / SODBEntries.Num()) : 0.0,
		KeySeconds, QuerySeconds);

	TArray<UE::DerivedData::FCacheKey> AllKeys = MoveTemp(S.ExistsKeys);
	Plan.CachedKeys.Reset();
	Plan.CachedKeys.Reserve(Plan.NumHits);
	Plan.IndicesToCompile.Reserve(Plan.NumMisses);
	Plan.MissSodbKeyToCacheKey.Reserve(Plan.NumMisses);
	for (int32 i = 0; i < SODBEntries.Num(); ++i)
	{
		if (S.ExistsIsHit[i])
		{
			Plan.CachedKeys.Add(AllKeys[i]);
		}
		else
		{
			Plan.MissSodbKeyToCacheKey.Add(SODBEntries[i].Key, AllKeys[i]);
			Plan.IndicesToCompile.Add(i);
		}
	}
	S.ExistsIsHit.Empty();
}

/** Build the FPSDBMetadata once from Common/Job. */
static FPSDBMetadata BuildJobMetadata(
	const FApplicationDesc& AppDesc,
	const FASDCompileJobItem&   Job)
{
	FPSDBMetadata Metadata;
	Metadata.AppName       = AppDesc.AppName;
	Metadata.ExeFilename   = AppDesc.ExeFilename;
	Metadata.EngineName    = AppDesc.EngineName;
	Metadata.AppVersion    = AppDesc.AppVersion;
	Metadata.EngineVersion = AppDesc.EngineVersion;
	Metadata.Abi           = Job.ABI;
	Metadata.Family        = Job.AdapterFamily;
	return Metadata;
}

// ================================================================================================
// Step 2a -- DDC fetch of the cache hits.
// ================================================================================================

/** Fetch and decode the plan's cache hits. A dedicated thread polls the request owner,
 *  requests cancellation after five minutes, and drains callbacks before completing the task.
 *  Failed downloads or decodes are omitted from the result. */
static UE::Tasks::TTask<TArray<FPSDBEntry>> LaunchFetch(const FCompilePlan& Plan)
{
	using namespace UE::DerivedData;
	using namespace UE::Tasks;

	TRACE_CPUPROFILER_EVENT_SCOPE(DDC_FetchKick);
	ICache* Cache = Plan.CachedKeys.IsEmpty() ? nullptr : TryGetCache();
	if (!Cache)
	{
		return MakeCompletedTask<TArray<FPSDBEntry>>();
	}

	TArray<FCacheGetRequest> Requests;
	Requests.Reserve(Plan.CachedKeys.Num());
	for (const FCacheKey& Key : Plan.CachedKeys)
	{
		FCacheGetRequest R;
		R.Name   = TEXTVIEW("ASDPSDB.Get");
		R.Key    = Key;
		R.Policy = FCacheRecordPolicy(ECachePolicy::Default);
		Requests.Add(MoveTemp(R));
	}

	// Shared between the response callbacks (DDC threads) and the finalizer task.
	struct FFetchState
	{
		FCriticalSection   Lock;
		TArray<FPSDBEntry> Decoded;
	};
	TSharedRef<FFetchState, ESPMode::ThreadSafe> State = MakeShared<FFetchState, ESPMode::ThreadSafe>();

	TUniquePtr<FRequestOwner> Owner = MakeUnique<FRequestOwner>(EPriority::Normal);
	Cache->Get(Requests, *Owner, [State](FCacheGetResponse&& Response)
	{
		if (Response.Status != EStatus::Ok)
		{
			// TOCTOU: a confirmed hit may be evicted before Get completes, leaving the PSDB short.
			UE_LOGF(LogASDTool, Warning, "DDC: Get failed for a confirmed hit (TOCTOU eviction); entry will be absent from this PSDB");
			return;
		}
		FPSDBEntry Pso;
		if (DecodeCacheRecord(Response.Record, Pso))
		{
			FScopeLock SL(&State->Lock);
			State->Decoded.Add(MoveTemp(Pso));
		}
	});

	// Keep the request owner alive until callbacks finish, then signal the finalizer.
	// Cancellation drains outstanding requests; the deadline is not a hard time bound.
	FTaskEvent FetchDone{ UE_SOURCE_LOCATION };
	constexpr double FetchTimeoutSec = 5.0 * 60.0;
	Async(EAsyncExecution::Thread, [Owner = MoveTemp(Owner), FetchDone, FetchTimeoutSec]() mutable
	{
		ON_SCOPE_EXIT { FetchDone.Trigger(); };
		TRACE_CPUPROFILER_EVENT_SCOPE(DDC_FetchWait);
		// Poll() returns true once all requests have completed and their callbacks have run,
		// so State->Decoded is fully populated when we return from here on the Poll() path.
		const double Deadline = FPlatformTime::Seconds() + FetchTimeoutSec;
		while (!Owner->Poll() && FPlatformTime::Seconds() < Deadline)
		{
			FPlatformProcess::Sleep(0.1f);
		}
		if (!Owner->Poll())
		{
			// Deadline elapsed before all requests completed -- cancel and drain so callbacks
			// don't fire into a freed State after this thread exits.
			UE_LOGF(LogASDTool, Error, "DDC fetch timed out after %.0f s -- cancelling and continuing with partial results", FetchTimeoutSec);
			Owner->Cancel();
			Owner->Wait();
		}
	});

	return Launch(UE_SOURCE_LOCATION, [State]() mutable { return MoveTemp(State->Decoded); }, FetchDone);
}

// ================================================================================================
// Step 3 (DDC put half) -- Build DDC put requests from compiled entries (host-side).
//
// Each compiled FPSDBEntry's GroupKey carries the originating 8-byte SODB key as its prefix
// (an IHV-layout assumption that has held for every plugin seen to date). We map that back to
// the cache key captured in PlanCompileJob and build a put record. A spike in unmapped entries
// means the IHV plugin changed its groupkey layout -- surfaced loudly so caching can't silently
// stop working.
// ================================================================================================
static void BuildPutsFromCompiledEntries(
	const TArray<FPSDBEntry>&                               CompiledEntries,
	const TMap<TArray<uint8>, UE::DerivedData::FCacheKey>&  MissSodbKeyToCacheKey,
	TArray<UE::DerivedData::FCachePutRequest>&              OutPutRequests,
	FDDCPutStats&                                           PutStats)
{
	int32         NumMapped             = 0;
	int32         NumUnmapped           = 0;
	int32         FirstUnmappedNumBytes = 0;
	TArray<uint8> FirstUnmappedGroupKey;

	for (const FPSDBEntry& Pso : CompiledEntries)
	{
		bool bMapped = false;
		if (Pso.GroupKey.Num() >= 8)
		{
			// 8 == FSODBEntry key width (FShaderHash is 8-byte FXxHash64)
			TArray<uint8> SodbKey;
			SodbKey.SetNumUninitialized(8);
			FMemory::Memcpy(SodbKey.GetData(), Pso.GroupKey.GetData(), 8);

			if (const UE::DerivedData::FCacheKey* CacheKeyPtr = MissSodbKeyToCacheKey.Find(SodbKey))
			{
				// BuildCacheRecord requires ValueKeys/Types/Values to be the same length;
				// DecodeCacheRecord rejects any record where they aren't.
				if (Pso.ValueKeys.Num() != Pso.Types.Num() || Pso.Types.Num() != Pso.Values.Num())
				{
					// Mismatched arrays: entry skipped from DDC put and will be recompiled every run
					// until the IHV plugin produces consistent output. Surface as Error for visibility.
					UE_LOGF(LogASDTool, Error,
						"  DDC: skipping Put for a compiled entry with mismatched arrays "
						"(vk=%d types=%d values=%d) -- this entry will never be cached",
						Pso.ValueKeys.Num(), Pso.Types.Num(), Pso.Values.Num());
				}
				else
				{
					OutPutRequests.Add(UE::DerivedData::FCachePutRequest
					{
						/*Name    */ UE::FSharedString(TEXTVIEW("ASDPSDB.Put")),
						/*Record  */ BuildCacheRecord(*CacheKeyPtr, Pso),
						/*Policy  */ UE::DerivedData::FCacheRecordPolicy(UE::DerivedData::ECachePolicy::Default),
						/*UserData*/ 0
					});
					bMapped = true;
				}
			}
		}

		if (bMapped)
		{
			++NumMapped;
		}
		else
		{
			++NumUnmapped;
			PutStats.Skipped.fetch_add(1, std::memory_order_relaxed);
			if (NumUnmapped == 1)
			{
				FirstUnmappedNumBytes = Pso.GroupKey.Num();
				FirstUnmappedGroupKey = Pso.GroupKey;
			}
		}
	}

	if (NumUnmapped > 0)
	{
		FString HexPreview;
		const int32 PreviewBytes = FMath::Min(FirstUnmappedGroupKey.Num(), 16);
		for (int32 i = 0; i < PreviewBytes; ++i)
		{
			HexPreview += FString::Printf(TEXT("%02x"), FirstUnmappedGroupKey[i]);
		}

		UE_LOGF(LogASDTool, Error,
			"  DDC: %d / %d compiled PSO(s) could not be mapped back to a cache key and will NOT "
			"be cached -- the GroupKey -> SODB-key layout assumption may have changed. First "
			"unmapped GroupKey: %d bytes [%ls]",
			NumUnmapped, NumMapped + NumUnmapped, FirstUnmappedNumBytes, *HexPreview);
	}
}

/** Fire DDC.Put for every request without waiting. FRequestBarrier is required by FRequestOwner's
 *  contract for any request after the first. */
static void DispatchDDCPuts(
	UE::DerivedData::ICache&                    Cache,
	TArray<UE::DerivedData::FCachePutRequest>&  PutRequests,
	UE::DerivedData::FRequestOwner&             PutOwner,
	FCriticalSection&                           PutLock,
	FDDCPutStats&                               PutStats)
{
	if (PutRequests.IsEmpty())
	{
		return;
	}

	UE_LOGF(LogASDTool, Display, "  DDC: dispatching Put for %d compiled PSO(s)", PutRequests.Num());
	FScopeLock Lock(&PutLock);
	UE::DerivedData::FRequestBarrier Barrier(PutOwner);
	// Count before Put: callbacks may run inline. Job state stays alive through PutOwner.Wait().
	PutStats.Requested.fetch_add(PutRequests.Num(), std::memory_order_relaxed);
	Cache.Put(PutRequests, PutOwner, [&PutStats](UE::DerivedData::FCachePutResponse&& Response)
	{
		if (Response.Status == UE::DerivedData::EStatus::Ok)
		{
			PutStats.Succeeded.fetch_add(1, std::memory_order_relaxed);
		}
		else
		{
			PutStats.Failed.fetch_add(1, std::memory_order_relaxed);
		}
	});
}

// ================================================================================================
// Merge task body. Fetch and compile have completed; decode shards and serialize the PSDB.
// ================================================================================================
static bool ValidateShardMetadata(const FPSDBMetadata& Actual, const FPSDBMetadata& Expected, const FString& Source)
{
	if (Actual.AppProfileVersion != Expected.AppProfileVersion)
	{
		ReportProfileVersionMismatch(Actual.AppProfileVersion, Expected.AppProfileVersion, Source);
		return false;
	}
	if (Actual.AppName != Expected.AppName || Actual.ExeFilename != Expected.ExeFilename
		|| Actual.EngineName != Expected.EngineName || Actual.AppVersion != Expected.AppVersion
		|| Actual.EngineVersion != Expected.EngineVersion || Actual.Abi != Expected.Abi || Actual.Family != Expected.Family)
	{
		UE_LOGF(LogASDTool, Error, "PSDB shard identity does not match the compile job: %ls", *Source);
		return false;
	}
	return true;
}

static bool ValidateCompiledEntries(
	const FJobState& S,
	const FCompileReport& Report,
	const TArray<FPSDBEntry>& Entries,
	FString& OutError)
{
	TArray<FString> RequestedKeys;
	TSet<FString> RemainingKeys;
	for (int32 Index : S.Plan.IndicesToCompile)
	{
		const FString Key = GroupKeyToString((*S.SODBEntries)[Index].Key);
		if (RemainingKeys.Contains(Key))
		{
			OutError = TEXT("Duplicate requested GroupKey");
			return false;
		}
		RemainingKeys.Add(Key);
		RequestedKeys.Add(Key);
	}
	if (S.bValidateCompileReport && !RequestedKeys.IsEmpty())
	{
		// Dispatchers validate transport IDs; the host validates the aggregate key accounting.
		if (Report.bFatal || !ValidateCompileReport(Report, Report.RequestId, Report.BatchId, RequestedKeys, OutError))
		{
			if (OutError.IsEmpty())
			{
				OutError = Report.FatalStage + TEXT(": ") + Report.Error;
			}
			return false;
		}
		for (const FCompileOutcomeRecord& Outcome : Report.Outcomes)
		{
			if (RemainingKeys.Remove(Outcome.GroupKey) != 1)
			{
				OutError = TEXT("Duplicate or unrequested outcome GroupKey");
				return false;
			}
		}
		if (Entries.Num() != Report.NumSucceeded)
		{
			OutError = TEXT("Compiled entry count disagrees with report successes");
			return false;
		}
	}
	for (const FPSDBEntry& Entry : Entries)
	{
		if (RemainingKeys.Remove(GroupKeyToString(Entry.GroupKey)) != 1)
		{
			OutError = TEXT("Duplicate, failed, or unrequested compiled GroupKey");
			return false;
		}
	}
	if (!RemainingKeys.IsEmpty())
	{
		OutError = TEXT("Requested GroupKeys are missing from compiled entries and outcomes");
		return false;
	}
	return true;
}

static void MergeAndSerializeJob(
	FJobState&                       S,
	UE::DerivedData::FRequestOwner&  PutOwner,
	FCriticalSection&                PutLock)
{
	using namespace UE::DerivedData;

	TRACE_CPUPROFILER_EVENT_SCOPE(MergeAndSerializeJob);
	const double MergeStart = FPlatformTime::Seconds();
	const FASDCompileJobItem& Job = *S.Job;

	TArray<FPSDBEntry> CachedEntries = MoveTemp(S.FetchTask.GetResult());
	FCompileDispatchResult CompileResult = MoveTemp(S.CompileTask.GetResult());
	S.UbaTempDir = MoveTemp(CompileResult.UbaTempDir);

	const int32 NumRepresentations = int32(!CompileResult.Entries.IsEmpty())
		+ int32(!CompileResult.ShardPSDBBytes.IsEmpty()) + int32(!CompileResult.ShardPSDBPaths.IsEmpty());
	checkf(NumRepresentations <= 1, TEXT("Compile dispatch must return only one result representation"));

	TArray<FPSDBEntry> CompiledEntries = MoveTemp(CompileResult.Entries);
	if (!CompileResult.ShardPSDBBytes.IsEmpty())
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(MergeReadMemoryShards);
		for (TArray<uint8>& ShardBytes : CompileResult.ShardPSDBBytes)
		{
			TArray<FPSDBEntry> ShardEntries;
			FPSDBMetadata ShardMeta;
			const bool bReadOk = ReadPSDBEntriesFromMemory(ShardBytes, ShardMeta, ShardEntries);
			if (!bReadOk)
			{
				UE_LOGF(LogASDTool, Error, "  [Merge] Failed to read in-memory PSDB shard (%d bytes)", ShardBytes.Num());
			}
			ShardBytes.Empty();
			if (!bReadOk)
			{
				MarkCompileReportFatal(CompileResult.Report, TEXT("merge"), TEXT("Shard decoding, metadata, or result validation failed"));
				continue;
			}
			if (!ValidateShardMetadata(ShardMeta, S.Metadata, TEXT("in-memory shard")))
			{
				MarkCompileReportFatal(CompileResult.Report, TEXT("merge"), TEXT("Shard decoding, metadata, or result validation failed"));
				continue;
			}
			CompiledEntries.Append(MoveTemp(ShardEntries));
		}
	}
	else if (!CompileResult.ShardPSDBPaths.IsEmpty())
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(MergeReadShards);
		for (const FString& ShardPath : CompileResult.ShardPSDBPaths)
		{
			TArray<FPSDBEntry> ShardEntries;
			FPSDBMetadata ShardMeta;
			if (!ReadPSDBEntries(ShardPath, EPSDBBackend::Sql, ShardMeta, ShardEntries))
			{
				UE_LOGF(LogASDTool, Warning, "  [Merge] Failed to read PSDB shard %ls", *ShardPath);
				MarkCompileReportFatal(CompileResult.Report, TEXT("merge"), TEXT("Shard decoding, metadata, or result validation failed"));
				continue;
			}
			if (!ValidateShardMetadata(ShardMeta, S.Metadata, ShardPath))
			{
				MarkCompileReportFatal(CompileResult.Report, TEXT("merge"), TEXT("Shard decoding, metadata, or result validation failed"));
				continue;
			}
			CompiledEntries.Append(MoveTemp(ShardEntries));
		}
	}

	FString ValidationError;
	if (!CompileResult.Report.bFatal && !ValidateCompiledEntries(S, CompileResult.Report, CompiledEntries, ValidationError))
	{
		UE_LOGF(LogASDTool, Error, "  [Merge] Compiled result validation failed for %ls: %ls", *Job.OutputPath, *ValidationError);
		MarkCompileReportFatal(CompileResult.Report, TEXT("merge"), TEXT("Shard decoding, metadata, or result validation failed"));
	}
	if (CompileResult.Report.bFatal)
	{
		// Never cache or serialize untrusted results, even if some shards decoded successfully.
		CompiledEntries.Empty();
	}

	S.Report = MoveTemp(CompileResult.Report);
	S.NumTransientFailed = 0;
	S.NumDeterministicOmitted = 0;
	// Exe emits no per-PSO outcomes; its exact-membership check already makes omissions fatal.
	for (const FCompileOutcomeRecord& Outcome : S.Report.Outcomes)
	{
		if (Outcome.Outcome == ECompileOutcome::Succeeded || Outcome.Outcome == ECompileOutcome::SkippedUnsupported)
		{
			continue;
		}
		if (Outcome.Outcome == ECompileOutcome::CompilerFailure && IsTransientCompileHResult(Outcome.HResult))
		{
			++S.NumTransientFailed;
		}
		else
		{
			// MalformedInput is deterministic even if its HRESULT happens to be transient.
			++S.NumDeterministicOmitted;
		}
	}
	if (S.Report.bFatal && !WriteCompileReport(Job.OutputPath + TEXT(".report.json"), S.Report))
	{
		UE_LOGF(LogASDTool, Error, "Failed to persist fatal merge report: %ls", *Job.OutputPath);
	}
	S.NumDecoded  = CachedEntries.Num();
	S.NumCompiled = CompiledEntries.Num();

	if (S.NumDecoded < S.Plan.NumHits)
	{
		// TODO: Retain failed fetch/decode keys and dispatch recovery compilation before merge.
		UE_LOGF(LogASDTool, Warning,
			"  DDC: %d / %d hit record(s) were not fetched or decoded -- entries are absent from this PSDB",
			S.Plan.NumHits - S.NumDecoded, S.Plan.NumHits);
	}

	// Step 3 (DDC put half): cache the newly-compiled entries (host-only; workers never touch DDC).
	if (S.Plan.bCacheEnabled && !S.Report.bFatal && !CompiledEntries.IsEmpty())
	{
		if (ICache* Cache = TryGetCache())
		{
			TArray<FCachePutRequest> PutRequests;
			BuildPutsFromCompiledEntries(CompiledEntries, S.Plan.MissSodbKeyToCacheKey, PutRequests, S.PutStats);
			DispatchDDCPuts(*Cache, PutRequests, PutOwner, PutLock, S.PutStats);
		}
	}

	// Serialize cached and compiled entries together, including all-cached jobs.
	TArray<FPSDBEntry> AllEntries = MoveTemp(CachedEntries);
	AllEntries.Append(MoveTemp(CompiledEntries));

	// Unsupported skips are counted here, not in NumDeterministicOmitted. DDC hits that fail to fetch or decode have no outcome record, so retain the written-count safety net.
	const int32 NumExpectedWritten = S.Plan.NumTotalPSOs - S.Report.NumSkippedUnsupported - S.NumDeterministicOmitted;
	const int32 NumDdcShortfall = FMath::Max(0, S.Plan.NumHits - S.NumDecoded);
	const bool bDeterministicEmpty = AllEntries.IsEmpty()
		&& !S.Report.bFatal
		&& S.NumTransientFailed == 0
		&& NumDdcShortfall == 0
		&& NumExpectedWritten == 0;

	if (S.Report.bFatal)
	{
		UE_LOGF(LogASDTool, Error, "  Refusing to serialize a PSDB after fatal dispatch failure: %ls", *Job.OutputPath);
	}
	else if (AllEntries.IsEmpty() && !bDeterministicEmpty)
	{
		S.bPartial = S.NumTransientFailed > 0 || NumDdcShortfall > 0 || NumExpectedWritten > 0;
		UE_LOGF(LogASDTool, Error, "  No complete PSDB entries to write for: %ls", *Job.OutputPath);
		if (S.bPartial)
		{
			UE_LOGF(LogASDTool, Warning,
				"  PSDB is PARTIAL: wrote 0 / %d expected PSO(s), %d unsupported, %d deterministic omitted, %d transient failed, %d DDC hit(s) not decoded.",
				NumExpectedWritten, S.Report.NumSkippedUnsupported, S.NumDeterministicOmitted,
				S.NumTransientFailed, NumDdcShortfall);
		}
	}
	else
	{
		if (!WritePSDBEntriesToMemory(S.Metadata, AllEntries, S.SerializedPSDB))
		{
			UE_LOGF(LogASDTool, Error, "  Failed to serialize PSDB in memory: %ls", *Job.OutputPath);
		}
		else
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(HashBuffer);

			S.PSDBId = FIoHash::HashBuffer(S.SerializedPSDB.GetData(), S.SerializedPSDB.Num());
			S.PSDBSize = S.SerializedPSDB.Num();
			S.bIdentityOk = !S.PSDBId.IsZero();
			S.bSerializeOk = S.bIdentityOk;
			S.NumWritten = AllEntries.Num();
			if (!S.bIdentityOk)
			{
				UE_LOGF(LogASDTool, Error, "  Failed to hash serialized PSDB: %ls", *Job.OutputPath);
			}
			if (S.NumTransientFailed > 0 || NumDdcShortfall > 0 || S.NumWritten < NumExpectedWritten)
			{
				S.bPartial = true;
				const int32 NumUnaccounted = FMath::Max(0, NumExpectedWritten - S.NumWritten);
				UE_LOGF(LogASDTool, Warning,
						"  PSDB is PARTIAL: wrote %d / %d expected PSO(s), %d unsupported, %d deterministic omitted, %d transient failed, %d DDC hit(s) not decoded, %d unaccounted.",
						S.NumWritten, NumExpectedWritten, S.Report.NumSkippedUnsupported, S.NumDeterministicOmitted,
						S.NumTransientFailed, NumDdcShortfall, NumUnaccounted);
			}
			else if (S.Report.NumSkippedUnsupported + S.NumDeterministicOmitted > 0)
			{
				UE_LOGF(LogASDTool, Display,
						"  PSDB omitted %d unsupported and %d deterministic-failure PSO(s).",
						S.Report.NumSkippedUnsupported, S.NumDeterministicOmitted);
			}
			if (bDeterministicEmpty)
			{
				UE_LOGF(LogASDTool, Display, "  All PSOs were unsupported or deterministically omitted; writing an empty PSDB: %ls", *Job.OutputPath);
			}
			UE_LOGF(LogASDTool, Display, "  PSDB serialized: %d PSO(s) -> %ls",
					AllEntries.Num(), *Job.OutputPath);
		}
	}

	// Release job-local scratch. The shared input cache still retains the SODB for the run.
	S.SODBEntries.Reset();
	S.Plan.CachedKeys.Empty();
	S.Plan.IndicesToCompile.Empty();
	S.Plan.MissSodbKeyToCacheKey.Empty();

	S.MergeSeconds = FPlatformTime::Seconds() - MergeStart;
}

// ================================================================================================
// UBA returns an asynchronous completion task directly. Local compilation runs in a launched
// task and may wait for its local child processes. Merge consumes only completed results.
// ================================================================================================

static UE::Tasks::TTask<FCompileDispatchResult> DispatchCompileJob(
	const FCompilePSDBPipelineConfig& Config,
	TSharedRef<const TArray<FSODBEntry>> SODBEntries,
	TArray<int32> IndicesToCompile,
	const ASDCore::FASDCompileJobItem& Job,
	const ASDCore::FApplicationDesc& AppDesc,
	uint64 ExpectedProfileVersion,
	int32 JobIndex,
	const FSharedSODBSplit* SharedSplit)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(DispatchCompileJob);
	using namespace UE::Tasks;

	if (Config.DispatchMode == EDispatchMode::UBA)
	{
		check(Config.UbaController && SharedSplit);
		FUbaCompileOptions Options;
		Options.bShardsInMemory = Config.bUBAShardsInMemory;
		Options.TempRoot = Config.TempRoot;
		Options.JobIndex = JobIndex;
		// CompileUBA owns its asynchronous dispatch state; no task worker waits for UBA.
		return CompileUBA(*Config.UbaController, *SODBEntries, IndicesToCompile, Job, AppDesc, Options, *SharedSplit);
	}
	else
	{
		FCompileOptions Options;
		Options.ExpectedProfileVersion = ExpectedProfileVersion;
		Options.Backend = Config.CompileBackend;
		Options.TempRoot = Config.TempRoot;
		Options.JobIndex = JobIndex;
		return Launch(UE_SOURCE_LOCATION,
			[SODBEntries, IndicesToCompile = MoveTemp(IndicesToCompile), Job, AppDesc, Options]() mutable
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(CompileLocal);
				return CompileLocal(*SODBEntries, IndicesToCompile, Job, AppDesc, Options);
			});
	}
}

// ================================================================================================
// Phase A -- profile + DDC exists + miss compile. No LaunchFetch: blob downloads share Cloud DDC's
// 8 HTTP connections with exists, so fetching during later exists is what made query time grow.
// Miss compiles do not use that pool; dispatch them here so they overlap remaining exists.
// Returns false if planning failed (no compile launched; reported in the summary).
// ================================================================================================
static bool PlanAndDispatchJob(
	FJobState&                       S,
	const FApplicationDesc&          AppDesc,
	const FCompilePSDBPipelineConfig& Config)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(PlanAndDispatchJob);
	using namespace UE::Tasks;

	const FASDCompileJobItem& Job = *S.Job;

	IFileManager::Get().MakeDirectory(*FPaths::GetPath(Job.OutputPath), true);

	S.Report.RequestId = Job.OutputPath;
	S.Report.BatchId = Job.OutputPath;
	S.Report.NumRequested = S.SODBEntries.IsValid() ? S.SODBEntries->Num() : 0;
	auto FailPlan = [&S, &Job](const FString& Error)
	{
		MarkCompileReportFatal(S.Report, TEXT("planning"), Error);
		if (!WriteCompileReport(Job.OutputPath + TEXT(".report.json"), S.Report))
		{
			UE_LOGF(LogASDTool, Error, "Failed to write fatal planning report: %ls", *Job.OutputPath);
		}
		return false;
	};

	// Profile identity is verified for every job before compile dispatch.
	check(S.bProfileOk);
	const uint64 ResolvedProfileVersion = S.Metadata.AppProfileVersion;

	// Step 1: keys + kick exists (no Wait). Compile dispatch is a continuation of ExistsDone.
	if (!S.SODBEntries.IsValid() || !PlanCompileJob(Job, *S.SODBEntries, Config.bUseDDCCache, ResolvedProfileVersion, S.Plan, S.ExistsKeys, S.ExistsKeySeconds))
	{
		S.SODBEntries.Reset();
		return FailPlan(TEXT("SODB read or compile planning failed"));
	}
	S.bValidateCompileReport = Config.CompileBackend == ECompileBackend::InProcess;
	S.bPlanOk    = true;
	S.Metadata   = BuildJobMetadata(AppDesc, Job);
	S.Metadata.AppProfileVersion = ResolvedProfileVersion;

	FTaskEvent ExistsDone{ UE_SOURCE_LOCATION };
	if (!S.Plan.bCacheEnabled)
	{
		ExistsDone.Trigger();
	}
	else
	{
		S.ExistsQueryStart = FPlatformTime::Seconds();
		KickExistenceCheck(S, ExistsDone);
	}

	S.ExistsTask = Launch(UE_SOURCE_LOCATION,
		[&S, &Config, AppDesc, ExistsDone]
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FinishExistsAndDispatch);
		const double QuerySeconds = S.Plan.bCacheEnabled
			? (FPlatformTime::Seconds() - S.ExistsQueryStart)
			: 0.0;
		if (S.Plan.bCacheEnabled)
		{
			FinishExistenceCheck(S, S.ExistsKeySeconds, QuerySeconds);
		}

		S.SubmitTime = FPlatformTime::Seconds();
		if (S.Plan.IndicesToCompile.IsEmpty())
		{
			FCompileDispatchResult Result;
			Result.Report.RequestId = S.Job->OutputPath;
			Result.Report.BatchId = S.Job->OutputPath;
			if (!WriteCompileReport(S.Job->OutputPath + TEXT(".report.json"), Result.Report))
			{
				MarkCompileReportFatal(Result.Report, TEXT("report"), TEXT("Failed to write all-cached compile report"));
				UE_LOGF(LogASDTool, Error, "Failed to write all-cached compile report: %ls", *S.Job->OutputPath);
			}
			S.CompileTask = MakeCompletedTask<FCompileDispatchResult>(MoveTemp(Result));
		}
		else
		{
			S.CompileTask = DispatchCompileJob(Config, S.SODBEntries.ToSharedRef(), S.Plan.IndicesToCompile, *S.Job, AppDesc, S.Metadata.AppProfileVersion, S.JobIndex, S.SharedSplit);
		}

		S.CompileTimed = Launch(UE_SOURCE_LOCATION,
			[&S] { S.CompileSeconds = FPlatformTime::Seconds() - S.SubmitTime; },
			Prerequisites(S.CompileTask));
	}, Prerequisites(ExistsDone));

	return true;
}

// ================================================================================================
// Phase B -- fetch -> merge -> compress -> write. Call after all existence queries finish
// (or after this job's query in sequential mode). Merge also waits for compilation.
// Miss-only jobs receive an empty completed FetchTask.
// ================================================================================================
static void ScheduleJobFinalization(
	FJobState&                       S,
	const FCompilePSDBPipelineConfig& Config,
	UE::Tasks::FPipe&                MergePipe,
	UE::Tasks::FPipe&                CompressPipe,
	UE::Tasks::FPipe&                WritePipe,
	UE::DerivedData::FRequestOwner&  PutOwner,
	FCriticalSection&                PutLock)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ScheduleJobFinalization);
	using namespace UE::Tasks;

	check(S.CompileTask.IsValid() && S.CompileTimed.IsValid());

	S.FetchTask = LaunchFetch(S.Plan);

	const double FetchStart = FPlatformTime::Seconds();
	FTask FetchTimed = Launch(UE_SOURCE_LOCATION,
		[&S, FetchStart] { S.FetchSeconds = FPlatformTime::Seconds() - FetchStart; },
		Prerequisites(S.FetchTask));

	if (Config.bSerialMergeAndCompression)
	{
		S.MergeTask = MergePipe.Launch(UE_SOURCE_LOCATION,
			[&S, &PutOwner, &PutLock] { MergeAndSerializeJob(S, PutOwner, PutLock); },
			Prerequisites(FetchTimed, S.CompileTimed));
	}
	else
	{
		S.MergeTask = Launch(UE_SOURCE_LOCATION,
			[&S, &PutOwner, &PutLock] { MergeAndSerializeJob(S, PutOwner, PutLock); },
			Prerequisites(FetchTimed, S.CompileTimed));
	}

	// Compression and disk writing use separate stages so disk contention can be limited
	// independently of CPU work.
	auto CompressBody = [&S, &Config]
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(CompressPSDB);
		if (!S.bSerializeOk)
		{
			return;
		}
		if (!Config.bCompress)
		{
			S.bCompressOk = true;
			return;
		}

		const double CompressStart = FPlatformTime::Seconds();
		const int64 ChunkSize = (Config.CompressChunkSizeMB > 0)
			? (int64)Config.CompressChunkSizeMB * 1024 * 1024
			: (int64)ASDCore::DefaultCompressChunkSizeMB * 1024 * 1024;
		if (!ASDCore::CompressBuffer(S.SerializedPSDB, ASDCore::PSDBCompressedMagic, ChunkSize, Config.CompressRecipe, S.CompressedPSDB))
		{
			UE_LOGF(LogASDTool, Error, "  Compression failed for %ls", *S.Job->OutputPath);
			S.bCompressOk = false;
			S.SerializedPSDB.Empty();
			return;
		}
		S.bCompressOk = true;
		S.CompressSeconds = FPlatformTime::Seconds() - CompressStart;
		S.SerializedPSDB.Empty();
	};
	if (Config.bSerialMergeAndCompression)
	{
		S.CompressTask = CompressPipe.Launch(UE_SOURCE_LOCATION, MoveTemp(CompressBody), Prerequisites(S.MergeTask));
	}
	else
	{
		S.CompressTask = Launch(UE_SOURCE_LOCATION, MoveTemp(CompressBody), Prerequisites(S.MergeTask));
	}

	auto WriteBody = [&S, &Config]
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(PublishPSDB);
		if (!S.bSerializeOk || !S.bCompressOk)
		{
			S.SerializedPSDB.Empty();
			S.CompressedPSDB.Empty();
			return;
		}

		TConstArrayView64<uint8> OutputBytes = Config.bCompress
			? TConstArrayView64<uint8>(S.CompressedPSDB.GetData(), S.CompressedPSDB.Num())
			: TConstArrayView64<uint8>(S.SerializedPSDB.GetData(), S.SerializedPSDB.Num());

		const double WriteStart = FPlatformTime::Seconds();
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(WritePSDBFile);
			S.bWriteOk = ASDCore::WriteBufferToFileAtomically(OutputBytes, S.Job->OutputPath);
		}
		if (!S.bWriteOk)
		{
			UE_LOGF(LogASDTool, Error, "  Failed to write PSDB artifact: %ls", *S.Job->OutputPath);
			S.SerializedPSDB.Empty();
			S.CompressedPSDB.Empty();
			S.WriteSeconds = FPlatformTime::Seconds() - WriteStart;
			return;
		}

		{
			TRACE_CPUPROFILER_EVENT_SCOPE(HashPSDBFile);
			S.bWriteOk = ASDCore::HashFileContents(S.Job->OutputPath, S.ArtifactId, S.ArtifactSize);
		}
		S.WriteSeconds = FPlatformTime::Seconds() - WriteStart;
		if (!S.bWriteOk)
		{
			UE_LOGF(LogASDTool, Error, "  Failed to hash published PSDB: %ls", *S.Job->OutputPath);
		}
		S.SerializedPSDB.Empty();
		S.CompressedPSDB.Empty();
	};
	if (Config.bParallelDiskWrite)
	{
		S.WriteTask = Launch(UE_SOURCE_LOCATION, MoveTemp(WriteBody), Prerequisites(S.CompressTask));
	}
	else
	{
		S.WriteTask = WritePipe.Launch(UE_SOURCE_LOCATION, MoveTemp(WriteBody), Prerequisites(S.CompressTask));
	}

	S.Complete.AddPrerequisites(S.WriteTask);
	S.Complete.Trigger();
}

// ================================================================================================
// End-of-run diagnostics. Excluded jobs do not prevent publishing other complete groups.
// ================================================================================================
// Partial outputs remain on disk for diagnosis but are never published to the manifest.
static bool IsJobPublishable(const FJobState& S)
{
	return S.bPlanOk && !S.Report.bFatal && S.bSerializeOk && S.bCompressOk && S.bWriteOk && S.bIdentityOk && !S.bPartial;
}

static FString MakeJobGroupKey(const FASDCompileJobItem& Job)
{
	return Job.AdapterFamily + TEXT("|") + LexToString(Job.ABI);
}

// A (family, ABI) group publishes only when every job in it is publishable, so the manifest never
// replaces a baseline group with an incomplete set. Returns false when one group carries different
// CompileInputsIds, which means the job list broke the setup invariant.
static bool CollectPublishableGroups(const TArray<TUniquePtr<FJobState>>& States, TSet<FString>& OutGroups)
{
	TMap<FString, FIoHash> GroupInputs;
	TSet<FString> BlockedGroups;
	for (const TUniquePtr<FJobState>& State : States)
	{
		const FASDCompileJobItem& Job = *State->Job;
		const FString GroupKey = MakeJobGroupKey(Job);
		if (const FIoHash* ExistingInputsId = GroupInputs.Find(GroupKey))
		{
			if (*ExistingInputsId != Job.CompileInputsId)
			{
				UE_LOGF(LogASDTool, Error, "Group %ls has mixed CompileInputsIds (%ls vs %ls) at %ls",
					*GroupKey, *LexToString(*ExistingInputsId), *LexToString(Job.CompileInputsId), *Job.OutputPath);
				return false;
			}
		}
		else
		{
			GroupInputs.Add(GroupKey, Job.CompileInputsId);
		}
		if (!IsJobPublishable(*State))
		{
			BlockedGroups.Add(GroupKey);
		}
	}

	OutGroups.Reset();
	for (const TPair<FString, FIoHash>& Pair : GroupInputs)
	{
		if (BlockedGroups.Contains(Pair.Key))
		{
			UE_LOGF(LogASDTool, Warning, "Group %ls is incomplete; withholding all of its outputs from the manifest.", *Pair.Key);
			continue;
		}
		OutGroups.Add(Pair.Key);
	}
	return true;
}

static void LogRunSummary(
	const TArray<TUniquePtr<FJobState>>& States,
	int32                                NumEmptyPSDBFailures,
	bool                                 bDDCEnabled,
	double                               PutWaitSeconds,
	double                               RunSeconds)
{
	int32 NumOk      = 0;
	int32 NumPartial = 0;
	int32 NumFailed  = 0;
	int64 TotalPutRequested = 0;
	int64 TotalPutSucceeded = 0;
	int64 TotalPutFailed = 0;
	int64 TotalPutSkipped = 0;
	struct FDdcSummaryRow
	{
		int32 JobIndex = INDEX_NONE;
		int32 Requested = 0;
		int32 Succeeded = 0;
		int32 Failed = 0;
		int32 Skipped = 0;
		bool bCacheEnabled = false;
	};
	TArray<FDdcSummaryRow> DdcRows;
	DdcRows.Reserve(States.Num());

	UE_LOGF(LogASDTool, Display, "");
	UE_LOGF(LogASDTool, Display, "=== CompilePSDBs Summary ===");
	UE_LOGF(LogASDTool, Display,
		"  %-4ls %-28ls %-14ls %-20ls %7ls %7ls %9ls %9ls %8ls %6ls %8ls %8ls %7ls %8ls %7ls",
		TEXT("Job"), TEXT("Family"), TEXT("ABI"), TEXT("SODB"),
		TEXT("PSOs"), TEXT("Hits"), TEXT("Compiled"), TEXT("Skipped"), TEXT("Written"),
		TEXT("OK"), TEXT("Fetch"), TEXT("Compile"), TEXT("Merge"), TEXT("Compress"), TEXT("Write"));
	for (int32 i = 0; i < States.Num(); ++i)
	{
		const FJobState& S = *States[i];
		const bool bJobOk = IsJobPublishable(S);
		if (S.bPartial)
		{
			++NumPartial;
			++NumFailed;
		}
		else if (!bJobOk)
		{
			++NumFailed;
		}
		else
		{
			++NumOk;
		}
		const TCHAR* Status = S.bPartial ? TEXT("PART") : !bJobOk ? TEXT("FAIL") : TEXT("OK");
		UE_LOGF(LogASDTool, Display,
			"  %-4d %-28ls %-14llu %-20ls %7d %7d %9d %9d %8d %6ls %7.1fs %7.1fs %6.1fs %7.1fs %6.1fs",
			i, *S.Job->AdapterFamily, S.Job->ABI, *S.Job->SODBName,
			S.Plan.NumTotalPSOs, S.Plan.NumHits, S.NumCompiled, S.Report.NumSkippedUnsupported, S.NumWritten,
			Status,
			S.FetchSeconds, S.CompileSeconds, S.MergeSeconds, S.CompressSeconds, S.WriteSeconds);

		FDdcSummaryRow& DdcRow = DdcRows.AddDefaulted_GetRef();
		DdcRow.JobIndex = i;
		DdcRow.Requested = S.PutStats.Requested.load(std::memory_order_relaxed);
		DdcRow.Succeeded = S.PutStats.Succeeded.load(std::memory_order_relaxed);
		DdcRow.Failed = S.PutStats.Failed.load(std::memory_order_relaxed);
		// PutOwner.Wait() has drained all callbacks before these relaxed atomic loads.
		DdcRow.Skipped = S.PutStats.Skipped.load(std::memory_order_relaxed);
		DdcRow.bCacheEnabled = S.Plan.bCacheEnabled;
		TotalPutRequested += DdcRow.Requested;
		TotalPutSucceeded += DdcRow.Succeeded;
		TotalPutFailed += DdcRow.Failed;
		TotalPutSkipped += DdcRow.Skipped;
	}

	if (!bDDCEnabled)
	{
		UE_LOGF(LogASDTool, Display, "  DDC.Put: disabled");
	}
	else if (TotalPutRequested == 0 && TotalPutSucceeded == 0 && TotalPutFailed == 0 && TotalPutSkipped == 0)
	{
		UE_LOGF(LogASDTool, Display, "  DDC.Put: enabled, no puts or skips");
	}
	else
	{
		UE_LOGF(LogASDTool, Display, "=== DDC.Put Summary ===");
		for (const FDdcSummaryRow& DdcRow : DdcRows)
		{
			UE_LOGF(LogASDTool, Display,
				"  DDC.Put job %d: requested=%d, succeeded=%d, failed=%d (includes canceled), skipped=%d%ls",
				DdcRow.JobIndex, DdcRow.Requested, DdcRow.Succeeded, DdcRow.Failed, DdcRow.Skipped,
				DdcRow.bCacheEnabled ? TEXT("") : TEXT(" (disabled for this job)"));
		}
		UE_LOGF(LogASDTool, Display,
			"  DDC.Put total: requested=%lld, succeeded=%lld, failed=%lld (includes canceled), skipped=%lld",
			static_cast<long long>(TotalPutRequested), static_cast<long long>(TotalPutSucceeded),
			static_cast<long long>(TotalPutFailed), static_cast<long long>(TotalPutSkipped));
		if (TotalPutFailed > 0)
		{
			UE_LOGF(LogASDTool, Warning, "  DDC.Put: %lld request(s) failed; failures are nonfatal",
				static_cast<long long>(TotalPutFailed));
		}
	}
	if (NumEmptyPSDBFailures > 0)
	{
		UE_LOGF(LogASDTool, Display,
			"  empty.psdb: %d (AdapterFamily, ABI) pair(s) failed to produce one", NumEmptyPSDBFailures);
	}
	if (bDDCEnabled && (TotalPutRequested > 0 || TotalPutSucceeded > 0 || TotalPutFailed > 0 || TotalPutSkipped > 0) && PutWaitSeconds > 0.05)
	{
		UE_LOGF(LogASDTool, Display,
			"  DDC.Put: drained in %.2fs (overlapped with the pipeline)", PutWaitSeconds);
	}
	UE_LOGF(LogASDTool, Display,
		"=== CompilePSDBs complete: %d succeeded, %d failed (including %d partial) in %.1fs ===",
		NumOk, NumFailed, NumPartial, RunSeconds);

}

// ================================================================================================
// Job-list validation (before any job is submitted) and empty.psdb production (after all tasks join).
// ================================================================================================

/** Reject job lists whose outputs would clobber each other: a shared PSDB path, or (with empty PSDB
 *  generation on) one output directory serving two (AdapterFamily, ABI) pairs. */
static bool ValidateCompileJobPaths(const FASDCompileJobList& JobList, bool bWriteEmptyPSDB)
{
	// Lowercased because TMap key equality is case-sensitive but these paths are not.
	auto NormalizePath = [](const FString& Path)
	{
		FString Normalized = FPaths::ConvertRelativePathToFull(Path);
		FPaths::NormalizeFilename(Normalized);
		return Normalized.ToLower();
	};

	TMap<FString, FString> OutputPathOwners;
	for (const FASDCompileJobItem& Job : JobList.Jobs)
	{
		const FString NormalizedOutputPath = NormalizePath(Job.OutputPath);
		if (const FString* ExistingSODBPath = OutputPathOwners.Find(NormalizedOutputPath))
		{
			UE_LOGF(LogASDTool, Error,
				"Duplicate PSDB output path '%ls' for jobs '%ls' and '%ls'",
				*Job.OutputPath, **ExistingSODBPath, *Job.SODBPath);
			return false;
		}
		OutputPathOwners.Add(NormalizedOutputPath, Job.SODBPath);
	}

	if (!bWriteEmptyPSDB)
	{
		return true;
	}

	TMap<FString, FString> EmptyDirectoryOwners;
	for (const FASDCompileJobItem& Job : JobList.Jobs)
	{
		if (FPaths::GetBaseFilename(Job.SODBPath).Equals(TEXT("empty"), ESearchCase::IgnoreCase))
		{
			UE_LOGF(LogASDTool, Error, "Cannot generate empty.psdb because input SODB is also named empty.sodb");
			return false;
		}

		// The generated file is named from the output directory, not from the SODB, so a job that
		// writes empty.psdb itself would be overwritten after its manifest hashes were recorded.
		if (FPaths::GetCleanFilename(Job.OutputPath).Equals(TEXT("empty.psdb"), ESearchCase::IgnoreCase))
		{
			UE_LOGF(LogASDTool, Error,
				"Cannot generate empty.psdb: job '%ls' already writes that filename", *Job.OutputPath);
			return false;
		}

		const FString NormalizedOutputDirectory = NormalizePath(FPaths::GetPath(Job.OutputPath));
		const FString PairKey = Job.AdapterFamily + TEXT("|") + LexToString(Job.ABI);
		if (const FString* ExistingPair = EmptyDirectoryOwners.Find(NormalizedOutputDirectory))
		{
			if (*ExistingPair != PairKey)
			{
				UE_LOGF(LogASDTool, Error,
					"Cannot generate empty.psdb: output directory '%ls' is shared by pairs '%ls' and '%ls'",
					*FPaths::GetPath(Job.OutputPath), **ExistingPair, *PairKey);
				return false;
			}
		}
		else
		{
			EmptyDirectoryOwners.Add(NormalizedOutputDirectory, PairKey);
		}
	}

	return true;
}

/** Write one content-free empty.psdb per (AdapterFamily, ABI) pair, reusing a publishable job's
 *  metadata so the empty database shares its identity. Never compressed, so PSDBId/PSDBSize serve
 *  as both artifact and installed identity. Entries carry absolute paths; the caller makes them
 *  manifest-relative. Returns the number of pairs that failed. */
// A group whose empty.psdb cannot be written is removed from InOutPublishableGroups so the
// manifest never publishes a group without its seed.
static int32 WriteEmptyPSDBs(
	const TArray<TUniquePtr<FJobState>>& States,
	TSet<FString>& InOutPublishableGroups,
	TArray<ASDCore::FASDPSDBManifestEntry>& OutEntries)
{
	int32 NumFailed = 0;
	TSet<FString> SeenPairs;
	for (const TUniquePtr<FJobState>& State : States)
	{
		const FJobState& S = *State;
		const FString GroupKey = MakeJobGroupKey(*S.Job);
		if (!InOutPublishableGroups.Contains(GroupKey))
		{
			continue;
		}

		bool bAlreadySeen = false;
		SeenPairs.Add(GroupKey, &bAlreadySeen);
		if (bAlreadySeen)
		{
			continue;
		}

		const FString Path = FPaths::GetPath(S.Job->OutputPath) / TEXT("empty.psdb");
		FIoHash PSDBId;
		int64   PSDBSize = 0;
		if (!WritePSDBEntries(Path, EPSDBBackend::Sql, S.Metadata, TConstArrayView<FPSDBEntry>()) ||
			!ASDCore::HashFileContents(Path, PSDBId, PSDBSize))
		{
			UE_LOGF(LogASDTool, Error, "  Failed to write or hash empty PSDB: %ls", *Path);
			++NumFailed;
			InOutPublishableGroups.Remove(GroupKey);
			continue;
		}

		UE_LOGF(LogASDTool, Display, "  Wrote empty PSDB: %ls (%lld bytes)",
			*Path, static_cast<long long>(PSDBSize));

		ASDCore::FASDPSDBManifestEntry& Entry = OutEntries.AddDefaulted_GetRef();
		Entry.AdapterFamily = S.Job->AdapterFamily;
		Entry.ABI          = S.Job->ABI;
		Entry.Path         = Path;
		Entry.ArtifactSize = PSDBSize;
		Entry.ArtifactId   = PSDBId;
		Entry.PSDBSize     = PSDBSize;
		Entry.PSDBId       = PSDBId;
		Entry.CompileInputsId = S.Job->CompileInputsId;
		Entry.CompilerVersion = S.Job->CompilerVersion;
	}
	return NumFailed;
}

static FString MakeStagingPathKey(const FString& Path)
{
	FString Key = FPaths::ConvertRelativePathToFull(Path);
	FPaths::NormalizeDirectoryName(Key);
	return Key.ToLower();
}

// Moves every publishable output to its immutable PSDBData/<PublishFolderId>/<Name> location next
// to the manifest. All destinations are checked before the first move because moves cannot be
// rolled back. Identical artifacts from an earlier attempt are reused; differing content fails.
// Moved-from family/ABI directories are removed once empty, without leaving the output root.
static bool StagePublishedOutputs(
	const FCompilePSDBPipelineConfig& Config,
	TArray<TUniquePtr<FJobState>>& States,
	const TSet<FString>& PublishableGroups,
	TArray<ASDCore::FASDPSDBManifestEntry>& EmptyEntries)
{
	struct FStagedMove
	{
		FString Source;
		FString Destination;
		FString* PathToUpdate = nullptr;
		FIoHash ArtifactId;
		int64 ArtifactSize = 0;
		bool bReuseDestination = false;
	};

	const FString PublishRoot = FPaths::GetPath(Config.ManifestPath);
	TArray<FStagedMove> Moves;
	for (TUniquePtr<FJobState>& State : States)
	{
		FJobState& S = *State;
		if (!PublishableGroups.Contains(MakeJobGroupKey(*S.Job)))
		{
			continue;
		}
		FStagedMove& Move = Moves.AddDefaulted_GetRef();
		Move.Source = S.Job->OutputPath;
		Move.Destination = PublishRoot / MakePublishedPSDBPath(
			S.Job->CompileInputsId, S.ArtifactId, FPaths::GetCleanFilename(S.Job->OutputPath));
		Move.PathToUpdate = &S.PublishedPath;
		Move.ArtifactId = S.ArtifactId;
		Move.ArtifactSize = S.ArtifactSize;
	}
	for (ASDCore::FASDPSDBManifestEntry& Entry : EmptyEntries)
	{
		FStagedMove& Move = Moves.AddDefaulted_GetRef();
		Move.Source = Entry.Path;
		Move.Destination = PublishRoot / MakePublishedPSDBPath(
			Entry.CompileInputsId, Entry.ArtifactId, FPaths::GetCleanFilename(Entry.Path));
		Move.PathToUpdate = &Entry.Path;
		Move.ArtifactId = Entry.ArtifactId;
		Move.ArtifactSize = Entry.ArtifactSize;
	}

	TSet<FString> Destinations;
	for (FStagedMove& Move : Moves)
	{
		bool bDuplicate = false;
		Destinations.Add(MakeStagingPathKey(Move.Destination), &bDuplicate);
		if (bDuplicate)
		{
			UE_LOGF(LogASDTool, Error, "Staged PSDB destination already taken: %ls (from %ls)", *Move.Destination, *Move.Source);
			return false;
		}
		if (!FPaths::FileExists(Move.Source))
		{
			UE_LOGF(LogASDTool, Error, "PSDB output to stage is missing: %ls", *Move.Source);
			return false;
		}
		if (FPaths::FileExists(Move.Destination))
		{
			FIoHash SourceHash;
			FIoHash DestinationHash;
			int64 SourceSize = 0;
			int64 DestinationSize = 0;
			if (!ASDCore::HashFileContents(Move.Source, SourceHash, SourceSize)
				|| !ASDCore::HashFileContents(Move.Destination, DestinationHash, DestinationSize)
				|| SourceHash != Move.ArtifactId || SourceSize != Move.ArtifactSize
				|| DestinationHash != Move.ArtifactId || DestinationSize != Move.ArtifactSize)
			{
				UE_LOGF(LogASDTool, Error, "Existing staged PSDB does not match the expected artifact: %ls (from %ls)", *Move.Destination, *Move.Source);
				return false;
			}
			Move.bReuseDestination = true;
		}
	}

	TSet<FString> SourceDirectories;
	for (FStagedMove& Move : Moves)
	{
		if (Move.bReuseDestination)
		{
			if (MakeStagingPathKey(Move.Source) != MakeStagingPathKey(Move.Destination)
				&& !IFileManager::Get().Delete(*Move.Source, /*RequireExists=*/true))
			{
				UE_LOGF(LogASDTool, Error, "Failed to remove redundant PSDB source: %ls", *Move.Source);
				return false;
			}
		}
		else if (!IFileManager::Get().Move(*Move.Destination, *Move.Source, /*Replace=*/false))
		{
			UE_LOGF(LogASDTool, Error, "Failed to stage PSDB %ls -> %ls", *Move.Source, *Move.Destination);
			return false;
		}
		*Move.PathToUpdate = Move.Destination;
		SourceDirectories.Add(FPaths::GetPath(Move.Source));
	}

	const FString OutputRoot = FPaths::ConvertRelativePathToFull(Config.OutputDir.IsEmpty() ? PublishRoot : Config.OutputDir);
	const FString OutputRootKey = MakeStagingPathKey(OutputRoot);
	for (const FString& SourceDirectory : SourceDirectories)
	{
		// Non-tree deletes fail on non-empty directories, which keeps failed outputs and reports.
		FString Directory = FPaths::ConvertRelativePathToFull(SourceDirectory);
		while (MakeStagingPathKey(Directory) != OutputRootKey && FPaths::IsUnderDirectory(Directory, OutputRoot)
			&& IFileManager::Get().DeleteDirectory(*Directory, /*RequireExists=*/false, /*Tree=*/false))
		{
			Directory = FPaths::GetPath(Directory);
		}
	}

	UE_LOGF(LogASDTool, Display, "Staged %d PSDB file(s) under %ls", Moves.Num(), *(PublishRoot / TEXT("PSDBData")));
	return true;
}

// ================================================================================================
// Public API -- Host-side PSDB compilation pipeline.
// ================================================================================================

static bool MakeManifestPathRelative(FString& Path, const FString& ManifestPath)
{
	if (!FPaths::MakePathRelativeTo(Path, *ManifestPath))
	{
		UE_LOGF(LogASDTool, Error, "Could not make PSDB path '%ls' relative to manifest '%ls'", *Path, *ManifestPath);
		return false;
	}
	Path.ReplaceInline(TEXT("\\"), TEXT("/"));
	return true;
}

static bool WritePipelineManifest(
	const FASDCompileJobList& JobList,
	const FCompilePSDBPipelineConfig& Config,
	const TArray<TUniquePtr<FJobState>>& States,
	const TSet<FString>& PublishableGroups,
	TArray<ASDCore::FASDPSDBManifestEntry>& EmptyEntries)
{
	ASDCore::FASDPSDBManifest Manifest;
	Manifest.SourceBuild = Config.SourceBuild;
	Manifest.Identity = JobList.AppDesc;
	bool bManifestSODBIdSet = false;
	for (const TUniquePtr<FJobState>& State : States)
	{
		const FJobState& S = *State;
		if (!PublishableGroups.Contains(MakeJobGroupKey(*S.Job)))
		{
			continue;
		}
		if (S.SODBId.IsZero())
		{
			UE_LOGF(LogASDTool, Error, "PSDB manifest entry has no valid SODB ID: %ls", *S.Job->OutputPath);
			return false;
		}
		ASDCore::FASDPSDBManifestEntry& Entry = Manifest.Files.AddDefaulted_GetRef();
		Entry.AdapterFamily = S.Job->AdapterFamily;
		Entry.ABI = S.Job->ABI;
		// The base is the manifest FILE path: MakePathRelativeTo strips its last component.
		Entry.Path = S.PublishedPath;
		if (!MakeManifestPathRelative(Entry.Path, Config.ManifestPath))
		{
			return false;
		}
		Entry.ArtifactSize = S.ArtifactSize;
		Entry.ArtifactId = S.ArtifactId;
		Entry.PSDBSize = S.PSDBSize;
		Entry.PSDBId = S.PSDBId;
		Entry.CompileInputsId = S.Job->CompileInputsId;
		Entry.CompilerVersion = S.Job->CompilerVersion;
		if (!bManifestSODBIdSet)
		{
			Manifest.SODBId = S.SODBId;
			bManifestSODBIdSet = true;
		}
		else if (Manifest.SODBId != S.SODBId)
		{
			UE_LOGF(LogASDTool, Error, "PSDB manifest contains multiple source SODB IDs");
			return false;
		}
	}
	for (ASDCore::FASDPSDBManifestEntry& EmptyEntry : EmptyEntries)
	{
		if (!MakeManifestPathRelative(EmptyEntry.Path, Config.ManifestPath))
		{
			return false;
		}
		Manifest.Files.Add(MoveTemp(EmptyEntry));
	}
	if (Manifest.Files.IsEmpty() || !bManifestSODBIdSet)
	{
		UE_LOGF(LogASDTool, Error, "No PSDBs available to publish; not writing manifest: %ls", *Config.ManifestPath);
		return false;
	}
	FString Error;
	if (!ASDCore::WriteASDPSDBManifest(Config.ManifestPath, Manifest, Error))
	{
		UE_LOGF(LogASDTool, Error, "Failed to write PSDB manifest: %ls", *Error);
		return false;
	}
	UE_LOGF(LogASDTool, Display, "Wrote PSDB manifest with %d file(s): %ls", Manifest.Files.Num(), *Config.ManifestPath);
	return true;
}

static void CleanupHostTemps(
	TMap<FString, FSharedSODBSplit>& SharedSplits,
	TArray<TUniquePtr<FJobState>>& States)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(CleanupHostTemps);
	for (TPair<FString, FSharedSODBSplit>& Pair : SharedSplits)
	{
		if (!Pair.Value.Dir.IsEmpty())
		{
			IFileManager::Get().DeleteDirectory(*Pair.Value.Dir, /*RequireExists=*/false, /*Tree=*/true);
			Pair.Value.Dir.Empty();
		}
	}
	for (TUniquePtr<FJobState>& S : States)
	{
		if (S.IsValid() && !S->UbaTempDir.IsEmpty())
		{
			IFileManager::Get().DeleteDirectory(*S->UbaTempDir, /*RequireExists=*/false, /*Tree=*/true);
			S->UbaTempDir.Empty();
		}
	}
}

static bool PrepareSharedSODBInputs(
	const FASDCompileJobList& JobList,
	const FCompilePSDBPipelineConfig& Config,
	TMap<FString, FSharedSODBSplit>& SharedSplits,
	TArray<TUniquePtr<FJobState>>& States)
{
	if (Config.bUseDDCCache)
	{
		UE::DerivedData::GetCache();
	}
	FVerifiedCompileInputs Verified;
	if (!VerifyCompileJobInputs(JobList, Verified))
	{
		return false;
	}
	const TMap<FString, FIoHash>& SODBIds = Verified.SODBIds;
	const TMap<FString, TSharedPtr<const TArray<FSODBEntry>>>& SODBCache = Verified.SODBCache;

	const int32 NumJobs = JobList.Jobs.Num();
	States.Reserve(NumJobs);
	if (Config.DispatchMode == EDispatchMode::UBA && NumJobs > 0)
	{
		const FString SplitParent = Config.TempRoot / TEXT("SODB_Shards");
		for (const TPair<FString, TSharedPtr<const TArray<FSODBEntry>>>& Pair : SODBCache)
		{
			if (!Pair.Value.IsValid() || Pair.Value->IsEmpty())
			{
				continue;
			}
			FSharedSODBSplit Split;
			if (!WriteSharedSODBSplit(SplitParent, *Pair.Value, Config.UbaBatchSize, Split))
			{
				UE_LOGF(LogASDTool, Error, "CompilePSDBs: failed to write shared SODB split for %ls", *Pair.Key);
				return false;
			}
			SharedSplits.Add(Pair.Key, MoveTemp(Split));
		}
	}

	for (int32 i = 0; i < NumJobs; ++i)
	{
		States.Add(MakeUnique<FJobState>());
	}

	// Prepare stable job state before any asynchronous planning or dispatch.
	for (int32 JobIndex = 0; JobIndex < NumJobs; ++JobIndex)
	{
		const FASDCompileJobItem& Job = JobList.Jobs[JobIndex];
		FJobState& S = *States[JobIndex];
		S.Job = &Job;
		S.JobIndex = JobIndex;
		S.Metadata = BuildJobMetadata(JobList.AppDesc, Job);
		S.Metadata.AppProfileVersion = Verified.AppProfileVersions[JobIndex];
		S.bProfileOk = true;
		S.SODBEntries = SODBCache.FindRef(Job.SODBPath);
		S.SharedSplit = SharedSplits.Find(Job.SODBPath);
		const FIoHash* SODBId = SODBIds.Find(Job.SODBPath);
		if (SODBId == nullptr)
		{
			UE_LOGF(LogASDTool, Error,
				"CompilePSDBs: verified SODB id disappeared for job %d (%ls abi %llu) at '%ls'",
				JobIndex, *Job.AdapterFamily, Job.ABI, *Job.SODBPath);
			return false;
		}
		S.SODBId = *SODBId;
	}

	return true;
}

static UE::Tasks::FTaskEvent ScheduleCompileJobs(
	const FASDCompileJobList& JobList,
	const FCompilePSDBPipelineConfig& Config,
	TArray<TUniquePtr<FJobState>>& States,
	UE::Tasks::FPipe& MergePipe,
	UE::Tasks::FPipe& CompressPipe,
	UE::Tasks::FPipe& WritePipe,
	UE::DerivedData::FRequestOwner& PutOwner,
	FCriticalSection& PutLock)
{
	using namespace UE::Tasks;
	FTaskEvent JobsComplete{ UE_SOURCE_LOCATION };
	for (const TUniquePtr<FJobState>& S : States)
	{
		JobsComplete.AddPrerequisites(S->Complete);
	}

	auto Finalize = [&Config, &MergePipe, &CompressPipe, &WritePipe, &PutOwner, &PutLock](FJobState& S)
	{
		ScheduleJobFinalization(S, Config, MergePipe, CompressPipe, WritePipe, PutOwner, PutLock);
	};

	if (Config.bSequential)
	{
		// Chain whole jobs, including failed plans, without blocking task workers.
		FTask Previous = MakeCompletedTask<void>();
		for (const TUniquePtr<FJobState>& State : States)
		{
			FJobState& S = *State;
			FTask PlanTask = Launch(UE_SOURCE_LOCATION, [&S, &JobList, &Config, Finalize]
			{
				if (!PlanAndDispatchJob(S, JobList.AppDesc, Config))
				{
					S.Complete.Trigger();
					return;
				}
				AddNested(Launch(UE_SOURCE_LOCATION, [&S, Finalize] { Finalize(S); }, S.ExistsTask));
			}, Previous);
			JobsComplete.AddPrerequisites(PlanTask);
			Previous = Launch(UE_SOURCE_LOCATION, [] {}, Prerequisites(PlanTask, S.Complete));
		}
		JobsComplete.AddPrerequisites(Previous);
	}
	else
	{
		// Compile misses as each query completes, but do not download hits until all queries
		// finish: both phases share the bounded DDC HTTP connection pool.
		FTaskEvent AllExistsComplete{ UE_SOURCE_LOCATION };
		for (const TUniquePtr<FJobState>& State : States)
		{
			FJobState& S = *State;
			if (PlanAndDispatchJob(S, JobList.AppDesc, Config))
			{
				AllExistsComplete.AddPrerequisites(S.ExistsTask);
			}
			else
			{
				S.Complete.Trigger();
			}
		}
		AllExistsComplete.Trigger();
		FTask ScheduleTask = Launch(UE_SOURCE_LOCATION, [&States, Finalize]
		{
			UE_LOGF(LogASDTool, Display, "CompilePSDBs: all exists done; kicking DDC fetch/merge/compress");
			for (const TUniquePtr<FJobState>& S : States)
			{
				if (S->bPlanOk)
				{
					Finalize(*S);
				}
			}
		}, AllExistsComplete);
		JobsComplete.AddPrerequisites(ScheduleTask);
	}

	JobsComplete.Trigger();
	return JobsComplete;
}

/** Requires caller-prepared clean output directories; the manifest describes only this run.
 *  Baseline filtering and manifest merging are handled outside this pipeline. */
int32 RunCompilePSDBPipeline(const FASDCompileJobList& JobList, FCompilePSDBPipelineConfig Config)
{
	GProfileVersionMismatch.store(false, std::memory_order_relaxed);
	using namespace UE::DerivedData;
	using namespace UE::Tasks;

	TRACE_CPUPROFILER_EVENT_SCOPE(RunCompilePSDBPipeline);

	// An explicit empty result distinguishes a no-op update from a compile that never ran.
	if (JobList.Jobs.IsEmpty())
	{
		if (Config.ManifestPath.IsEmpty())
		{
			UE_LOGF(LogASDTool, Error, "CompilePSDBs: 0 jobs requires -ManifestPath or -OutputDir to record an empty result");
			return 1;
		}

		ASDCore::FASDPSDBManifest EmptyManifest;
		EmptyManifest.SourceBuild = Config.SourceBuild;
		EmptyManifest.Identity = JobList.AppDesc;
		FString Error;
		if (!ASDCore::WriteASDPSDBManifest(Config.ManifestPath, EmptyManifest, Error))
		{
			UE_LOGF(LogASDTool, Error, "CompilePSDBs: failed to write empty PSDB manifest: %ls", *Error);
			return 1;
		}
		UE_LOGF(LogASDTool, Display, "CompilePSDBs: 0 jobs; wrote empty PSDB manifest: %ls", *Config.ManifestPath);
		return 0;
	}

	if (Config.TempRoot.IsEmpty())
	{
		const FString OutputRoot = Config.OutputDir.IsEmpty() ? FPaths::GetPath(Config.ManifestPath) : Config.OutputDir;
		if (OutputRoot.IsEmpty())
		{
			UE_LOGF(LogASDTool, Error, "CompilePSDBs: cannot derive a temporary root without an output or manifest path");
			return 1;
		}
		Config.TempRoot = FPaths::ConvertRelativePathToFull(OutputRoot / ASDTool::CompileTempDirectoryName);
	}
	UE_LOGF(LogASDTool, Display, "CompilePSDBs: preparing temporary root: %ls", *Config.TempRoot);
	if (!IFileManager::Get().DeleteDirectory(*Config.TempRoot, /*RequireExists=*/false, /*Tree=*/true)
		|| !IFileManager::Get().MakeDirectory(*Config.TempRoot, /*Tree=*/true))
	{
		UE_LOGF(LogASDTool, Error, "CompilePSDBs: failed to prepare temporary root: %ls", *Config.TempRoot);
		return 1;
	}

	if (Config.DispatchMode == EDispatchMode::UBA && Config.CompileBackend != ECompileBackend::InProcess)
	{
		UE_LOGF(LogASDTool, Error, "CompilePSDBs: UBA requires -CompileBackend=InProcess; Exe is local-only");
		return 1;
	}
	if (Config.DispatchMode == EDispatchMode::UBA && Config.UbaBatchSize <= 0)
	{
		UE_LOGF(LogASDTool, Error, "CompilePSDBs: -UBABatchSize must be positive");
		return 1;
	}

	// UBA dispatch acquires its distributed-build controller here (unless the caller already
	// supplied one). All UBA/Horde plumbing lives behind AcquireUbaController (CompileUBA.cpp);
	// the command layer only sets DispatchMode = UBA.
	if (Config.DispatchMode == EDispatchMode::UBA)
	{
		if (Config.UbaController == nullptr)
		{
			FString UbaError;
			Config.UbaController = AcquireUbaController(UbaError);
			if (!Config.UbaController)
			{
				UE_LOGF(LogASDTool, Error, "CompilePSDBs -UBA: %ls", *UbaError);
				return 1;
			}
		}
		else if (!Config.bUbaControllerAlreadyInitialized)
		{
			Config.UbaController->InitializeController();
		}
	}

	if (Config.DispatchMode == EDispatchMode::UBA && !Config.UbaController->SupportsVirtualFiles())
	{
		UE_LOGF(LogASDTool, Error, "CompilePSDBs: UBA controller must support virtual files for compile request and report transport");
		return 1;
	}

	const double RunStart    = FPlatformTime::Seconds();
	const int32  NumJobs     = JobList.Jobs.Num();
	if (!ValidateCompileJobPaths(JobList, Config.bWriteEmptyPSDB))
	{
		return 1;
	}

	UE_LOGF(LogASDTool, Display,
		"CompilePSDBs: %d job(s), dispatch=%ls, compress=%d, recipe=%ls, mode=%ls, chunk=%d MB, serial-merge-and-compression=%d, parallel-disk-write=%d%ls",
		NumJobs, DispatchModeToString(Config.DispatchMode), Config.bCompress ? 1 : 0,
		Config.CompressRecipe == ASDCore::ECompressRecipe::Optimal2Parallel ? TEXT("Optimal2") : TEXT("Normal"),
		Config.CompressRecipe == ASDCore::ECompressRecipe::Optimal2Parallel ? TEXT("parallel") : TEXT("plain"),
		Config.CompressRecipe == ASDCore::ECompressRecipe::Optimal2Parallel
			? (Config.CompressChunkSizeMB > 0 ? Config.CompressChunkSizeMB : ASDCore::DefaultCompressChunkSizeMB)
			: 0,
		Config.bSerialMergeAndCompression ? 1 : 0,
		Config.bParallelDiskWrite ? 1 : 0,
		Config.bSequential ? TEXT(" (sequential)") : TEXT(""));

	// PutOwner outlives all merge tasks and is drained after the pipeline.
	FRequestOwner PutOwner(EPriority::Normal);
	FCriticalSection PutLock;

	// SerialMergeAndCompression limits merge and compression concurrency separately, not queued buffers.
	// Writes are serial unless ParallelDiskWrite is enabled.
	FPipe MergePipe{ TEXT("ASDPSDBMerge") };
	FPipe CompressPipe{ TEXT("ASDPSDBCompress") };
	FPipe WritePipe{ TEXT("ASDPSDBWrite") };

	TMap<FString, FSharedSODBSplit> SharedSplits;
	TArray<TUniquePtr<FJobState>> States;
	bool bSetupComplete = false;
	ON_SCOPE_EXIT
	{
		if (!bSetupComplete)
		{
			CleanupHostTemps(SharedSplits, States);
		}
	};
	if (!PrepareSharedSODBInputs(JobList, Config, SharedSplits, States))
	{
		return 1;
	}
	bSetupComplete = true;

	FTaskEvent JobsComplete = ScheduleCompileJobs(JobList, Config, States, MergePipe, CompressPipe, WritePipe, PutOwner, PutLock);
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(WaitForCompileJobs);
		JobsComplete.Wait();
	}

	const double PutWaitStart = FPlatformTime::Seconds();
	PutOwner.Wait();
	const double PutWaitSeconds = FPlatformTime::Seconds() - PutWaitStart;
	int32 NumEmptyPSDBFailures = 0;
	TArray<ASDCore::FASDPSDBManifestEntry> EmptyEntries;

	const bool bProfileMismatch = HasProfileVersionMismatch();
	int32 NumManifestFailures = bProfileMismatch ? 1 : 0;
	if (bProfileMismatch)
	{
		UE_LOGF(LogASDTool, Error,
			"Application profile version mismatch detected during compilation; not publishing the PSDB manifest.");
	}

	TSet<FString> PublishableGroups;
	const bool bGroupsOk = CollectPublishableGroups(States, PublishableGroups);
	const bool bNoPublishable = bGroupsOk && !States.IsEmpty() && PublishableGroups.IsEmpty();
	if (!bGroupsOk)
	{
		NumManifestFailures = 1;
	}
	else if (bNoPublishable)
	{
		NumManifestFailures = 1;
		UE_LOGF(LogASDTool, Error, "No (family, ABI) group is publishable; skipping empty-PSDB and manifest writes.");
	}

	// A run that cannot publish must not leave a fresh empty.psdb behind.
	bool bCanPublish = !bProfileMismatch && bGroupsOk && !bNoPublishable;
	if (bCanPublish && Config.bWriteEmptyPSDB)
	{
		NumEmptyPSDBFailures = WriteEmptyPSDBs(States, PublishableGroups, EmptyEntries);
		if (PublishableGroups.IsEmpty())
		{
			UE_LOGF(LogASDTool, Error, "No (family, ABI) group remains publishable after empty-PSDB generation.");
			NumManifestFailures = 1;
			bCanPublish = false;
		}
	}

	if (bCanPublish && !JobList.Jobs.IsEmpty() && !Config.ManifestPath.IsEmpty())
	{
		const bool bManifestOk = StagePublishedOutputs(Config, States, PublishableGroups, EmptyEntries)
			&& WritePipelineManifest(JobList, Config, States, PublishableGroups, EmptyEntries);
		NumManifestFailures = bManifestOk ? 0 : 1;
	}

	CleanupHostTemps(SharedSplits, States);
	LogRunSummary(States, NumEmptyPSDBFailures, Config.bUseDDCCache, PutWaitSeconds, FPlatformTime::Seconds() - RunStart);
	return NumManifestFailures;
}

} // namespace ASDTool
