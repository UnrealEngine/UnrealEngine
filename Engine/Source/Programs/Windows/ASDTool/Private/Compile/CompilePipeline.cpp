// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompilePipeline.h"
#include "Compile/CompilerContext.h"

#include <atomic>
#include "Commands/ASDToolCommands.h"

#include "Setup/ASDCompileJobList.h"
#include "DDCCacheKey.h"
#include "ASDFiles/PSDBFile.h"
#include "ASDFiles/SODBFile.h"
#include "ASDCompression.h"
#include "ASDPSDBManifest.h"

#include "Async/Async.h"
#include "Async/ParallelFor.h"
#include "Tasks/Pipe.h"
#include "Tasks/Task.h"
#include "Containers/SharedString.h"
#include "HAL/PlatformTime.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"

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
	if (Text.Equals(TEXT("InProcess"), ESearchCase::IgnoreCase)) { OutBackend = ECompileBackend::InProcess; return true; }
	if (Text.Equals(TEXT("Exe"), ESearchCase::IgnoreCase))       { OutBackend = ECompileBackend::Exe;       return true; }
	return false;
}

bool ParseDispatchMode(const FString& Text, EDispatchMode& OutMode)
{
	if (Text.Equals(TEXT("Local"), ESearchCase::IgnoreCase)) { OutMode = EDispatchMode::Local; return true; }
	if (Text.Equals(TEXT("UBA"), ESearchCase::IgnoreCase))   { OutMode = EDispatchMode::UBA;   return true; }
	return false;
}

const TCHAR* CompileBackendToString(ECompileBackend Backend)
{
	switch (Backend)
	{
	case ECompileBackend::InProcess: return TEXT("InProcess");
	case ECompileBackend::Exe:       return TEXT("Exe");
	default:                         return TEXT("Unknown");
	}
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
// Pipeline state types + cross-job pipelining overview (UE::Tasks).
//
// Per job:
//   Plan (main thread, serial)
//     -> FetchTask (DDC Get; a private waiter thread polls FRequestOwner::Poll() with a
//          5-minute deadline, then triggers the finalizer -- no task worker blocked)
//     -> CompileTask (dispatcher-owned; contract: returns promptly, completes when done)
//     -> MergeTask on the merge pipe, Prerequisites(fetch, compile):
//          decode-shortfall warning, DDC puts, merge cached+compiled, write PSDB.
//          Pure processing -- no task kicking inside.
//     -> CompressTask, Prerequisites(merge): Kraken compression can only run once the
//          PSDB file exists. The node's body launches the Kraken dispatcher and waits it
//          via FTaskEvent (no AddNested). Nop when compression is disabled or write failed.
// Drain: wait compress nodes (transitively waits merges) -> PutOwner.Wait().
// ================================================================================================

/** Output of PlanCompileJob: everything the orchestrator needs after DDC phases 0+1. */
struct FCompilePlan
{
	// Hit-only cache keys, ready to feed into FetchCachedEntriesFromDDC.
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

/** All state for one in-flight job. Heap-allocated; its address must stay stable for the task
 *  and DDC-callback captures. */
struct FJobState
{
	const FASDCompileJobItem* Job = nullptr;

	// Shared SODB entries. This strong ref pins the (path-keyed, shared across jobs) array while
	// the job is in flight; released at the end of the merge task.
	TSharedPtr<const TArray<FSODBEntry>> SODBEntries;

	FCompilePlan  Plan;
	FPSDBMetadata Metadata;

	// DDC fetch of the hits (see LaunchFetch) and the dispatcher-owned compile. Symmetric:
	// both complete with their entries; the merge task GetResult()s both.
	UE::Tasks::TTask<TArray<FPSDBEntry>> FetchTask;
	UE::Tasks::TTask<FCompileDispatchResult> CompileTask;

	// Graph nodes -- both built up front in SubmitJob. CompressTask nops when compression is
	// disabled or the write failed; its body issues the dispatcher call (dependent dispatch)
	// and nests the result capture.
	UE::Tasks::FTask MergeTask;
	UE::Tasks::FTask CompressTask;

	// Results / stats for the end-of-run summary.
	bool   bPlanOk      = false;
	bool   bWriteOk     = false;
	bool   bCompressOk  = true;
	bool   bPartial     = false; // bWriteOk but NumWritten < NumTotalPSOs (some PSOs silently dropped)
	bool   bIdentityOk  = false;
	FIoHash SODBId;
	FIoHash PSDBId;
	int64   PSDBSize    = 0;
	FIoHash ArtifactId;
	int64   ArtifactSize = 0;
	int32  NumCompiled  = 0;
	int32  NumSkippedUnsupported = 0;
	int32  NumFailed = 0;
	bool   bDispatchFailed = false;
	int32  NumDecoded   = 0;
	int32  NumWritten   = 0;
	double SubmitTime     = 0.0;
	double FetchSeconds   = 0.0;   // submit -> fetch complete (wall)
	double CompileSeconds = 0.0;   // submit -> compile complete (wall, includes dispatcher queue time)
	double MergeSeconds   = 0.0;
};

// ================================================================================================
// Step 0 -- Read every SODB up front (shared, immutable snapshots).
// ================================================================================================

/** Read every unique SODB referenced by the job list, once, up front. Jobs share the resulting
 *  immutable snapshots. All SODBs stay resident for the whole run (decided 2026-06-10: clearer
 *  than a lazy weak-ptr cache; the MaxInFlight window still bounds fetch/compile result memory).
 *  A path that fails to read maps to null and its jobs fail at plan time. */
static TMap<FString, TSharedPtr<const TArray<FSODBEntry>>> ReadAllSODBs(
	const FASDCompileJobList& JobList,
	TMap<FString, FIoHash>& OutSODBIds)
{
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

// ================================================================================================
// Step 1 -- Plan: compute DDC keys on the shared SODB entries, existence check, split
// hits/misses. Entries are never copied -- everything downstream works on indices.
// ================================================================================================

static void ComputeCacheKeysParallel(
	const TArray<FSODBEntry>&            SODBEntries,
	const FIoHash&                       GlobalInputHash,
	TArray<UE::DerivedData::FCacheKey>&  OutKeys)
{
	OutKeys.SetNum(SODBEntries.Num());
	ParallelFor(SODBEntries.Num(), [&](int32 i)
	{
		OutKeys[i] = ComposePSODecCacheKey(GlobalInputHash, SODBEntries[i]);
	});
}

/** Existence check via Query|SkipData. OutIsHit is parallel to Keys; OutNumHits = popcount. */
static bool ExistenceCheck(
	TConstArrayView<UE::DerivedData::FCacheKey> Keys,
	TArray<bool>&                               OutIsHit,
	int32&                                      OutNumHits)
{
	using namespace UE::DerivedData;

	OutIsHit.Init(false, Keys.Num());
	OutNumHits = 0;

	if (Keys.IsEmpty())
	{
		return true;
	}

	ICache* Cache = TryGetCache();
	if (!Cache)
	{
		UE_LOGF(LogASDTool, Warning, "DDC: cache not available, skipping cache lookups");
		return false;
	}

	static const UE::FSharedString RequestName(TEXTVIEW("ASDPSDB.Exists"));

	TArray<FCacheGetRequest> Requests;
	Requests.Reserve(Keys.Num());
	for (int32 i = 0; i < Keys.Num(); ++i)
	{
		FCacheGetRequest R;
		R.Name     = RequestName;
		R.Key      = Keys[i];
		R.Policy   = FCacheRecordPolicy(ECachePolicy::Query | ECachePolicy::SkipData | ECachePolicy::SkipMeta);
		R.UserData = (uint64)i;
		Requests.Add(MoveTemp(R));
	}

	// EPriority::Blocking: we Wait() right after, so let DDC do work on this thread instead
	// of always offloading to workers.
	FRequestOwner Owner(EPriority::Blocking);
	FThreadSafeCounter Hits(0);

	Cache->Get(Requests, Owner, [&OutIsHit, &Hits](FCacheGetResponse&& Response)
	{
		const int32 i = (int32)Response.UserData;
		if (Response.Status == EStatus::Ok)
		{
			OutIsHit[i] = true;
			Hits.Increment();
		}
	});

	Owner.Wait();
	OutNumHits = Hits.GetValue();
	return true;
}

/** Run DDC phases 0 (key compute) + 1 (existence check) on the shared SODB entries; split into
 *  hit keys and miss indices. The entries themselves are never copied or moved -- the array is
 *  an immutable snapshot shared across every job that compiles the same SODB. */
static bool PlanCompileJob(
	const FASDCompileJobItem&   Job,
	const TArray<FSODBEntry>&   SODBEntries,
	bool                        bUseDDCCache,
	uint64                      AppProfileVersion,
	FCompilePlan&               OutPlan)
{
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
		// GetCache() loads the DerivedDataCache module on first call and returns a non-null
		// reference, so the existence of the cache is implied by reaching this branch.
		UE::DerivedData::GetCache();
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
	TArray<UE::DerivedData::FCacheKey> AllKeys;       // parallel to SODBEntries
	ComputeCacheKeysParallel(SODBEntries, GlobalInputHash, AllKeys);
	const double CachePhase0Sec = FPlatformTime::Seconds() - CachePhase0Start;

	const double CachePhase1Start = FPlatformTime::Seconds();
	TArray<bool> IsHit;
	if (!ExistenceCheck(AllKeys, IsHit, OutPlan.NumHits))
	{
		// Cache unavailable: degrade to a full compile AND drop bCacheEnabled so the merge does
		// not build puts against a dead cache. ExistenceCheck already logged the warning.
		OutPlan.bCacheEnabled = false;
		OutPlan.NumHits       = 0;
		OutPlan.IndicesToCompile.Reserve(SODBEntries.Num());
		for (int32 i = 0; i < SODBEntries.Num(); ++i)
		{
			OutPlan.IndicesToCompile.Add(i);
		}
		return true;
	}
	const double CachePhase1Sec = FPlatformTime::Seconds() - CachePhase1Start;

	OutPlan.NumMisses = SODBEntries.Num() - OutPlan.NumHits;
	UE_LOGF(LogASDTool, Display,
		"  DDC: %d / %d cache hits (%.1f%%) -- keys %.2fs, query %.2fs",
		OutPlan.NumHits, SODBEntries.Num(),
		SODBEntries.Num() > 0 ? (100.0 * OutPlan.NumHits / SODBEntries.Num()) : 0.0,
		CachePhase0Sec, CachePhase1Sec);

	// Build the hit-only key list for the fetch, and the miss index list while capturing each
	// miss's cache key for the Phase 3 puts.
	OutPlan.CachedKeys.Reserve(OutPlan.NumHits);
	OutPlan.IndicesToCompile.Reserve(OutPlan.NumMisses);
	OutPlan.MissSodbKeyToCacheKey.Reserve(OutPlan.NumMisses);
	for (int32 i = 0; i < SODBEntries.Num(); ++i)
	{
		if (IsHit[i])
		{
			OutPlan.CachedKeys.Add(AllKeys[i]);
		}
		else
		{
			OutPlan.MissSodbKeyToCacheKey.Add(SODBEntries[i].Key, AllKeys[i]);
			OutPlan.IndicesToCompile.Add(i);
		}
	}

	return true;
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

/** Kick the batched DDC Get for the plan's hits. Returns a task that completes with the decoded
 *  entries once every response has arrived. Aggregate completion is observed by a private waiter
 *  thread parked in FRequestOwner::Wait() -- the DDC API's only all-requests-done signal -- so
 *  no task worker is ever blocked; the finalizer task just moves the payload out. Same shape as
 *  CompileLocal: blocking wait on its own thread, task facing the graph. */
static UE::Tasks::TTask<TArray<FPSDBEntry>> LaunchFetch(const FCompilePlan& Plan)
{
	using namespace UE::DerivedData;
	using namespace UE::Tasks;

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
			// DEFERRED: recovery needs failed SODB indices and a supplementary compile before merge.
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

	// The waiter thread owns the request owner: Wait() returns only after every callback has
	// completed, so destroying the owner when the lambda ends is safe. ON_SCOPE_EXIT guarantees
	// the trigger on every path -- an untriggered event would deadlock the final drain.
	// Timeout: cancel after 5 minutes to match the compile path's hard cap. A hung DDC backend
	// would otherwise park this thread forever and prevent MergeTask from ever running.
	FTaskEvent FetchDone{ UE_SOURCE_LOCATION };
	constexpr double FetchTimeoutSec = 5.0 * 60.0;
	Async(EAsyncExecution::Thread, [Owner = MoveTemp(Owner), FetchDone, FetchTimeoutSec]() mutable
	{
		ON_SCOPE_EXIT { FetchDone.Trigger(); };
		// Poll() returns true once all requests have completed and their callbacks have run,
		// so State->Decoded is fully populated when we return from here on the Poll() path.
		// FRequestOwner API: Poll(), Cancel(), Wait(). No IsCanceled() method.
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
	TArray<UE::DerivedData::FCachePutRequest>&              OutPutRequests)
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
	UE::DerivedData::FRequestOwner&             PutOwner)
{
	if (PutRequests.IsEmpty())
	{
		return;
	}

	UE_LOGF(LogASDTool, Display, "  DDC: dispatching Put for %d compiled PSO(s)", PutRequests.Num());
	UE::DerivedData::FRequestBarrier Barrier(PutOwner);
	Cache.Put(PutRequests, PutOwner);
}

// ================================================================================================
// Merge task body (Step 3 + write + compress tail). Runs on the merge pipe -- serialized across
// jobs, so PutOwner/barrier access stays single-threaded and multi-GB PSDB writes never run in
// parallel against the same disk. Both prerequisites (fetch event, compile task) have completed
// when this runs.
// ================================================================================================
static void MergeAndWriteJob(
	FJobState&                       S,
	UE::DerivedData::FRequestOwner&  PutOwner)
{
	using namespace UE::DerivedData;

	const double MergeStart = FPlatformTime::Seconds();
	const FASDCompileJobItem& Job = *S.Job;

	TArray<FPSDBEntry> CachedEntries = MoveTemp(S.FetchTask.GetResult());
	FCompileDispatchResult CompileResult = MoveTemp(S.CompileTask.GetResult());
	TArray<FPSDBEntry> CompiledEntries = MoveTemp(CompileResult.Entries);
	S.NumSkippedUnsupported = CompileResult.NumSkippedUnsupported;
	S.NumFailed = CompileResult.NumFailed;
	S.bDispatchFailed = CompileResult.bDispatchFailed;
	S.NumDecoded  = CachedEntries.Num();
	S.NumCompiled = CompiledEntries.Num();

	if (S.NumDecoded < S.Plan.NumHits)
	{
		// Decode-shortfall = best-effort + loud warning. If the cache format version bumped, ALL
		// hits should fail decode and self-heal next run; a real decode bug stays visible.
		UE_LOGF(LogASDTool, Warning,
			"  DDC: %d / %d hit record(s) failed to decode -- will be recompiled on next run",
			S.Plan.NumHits - S.NumDecoded, S.Plan.NumHits);
	}

	// Step 3 (DDC put half): cache the newly-compiled entries (host-only; workers never touch DDC).
	if (S.Plan.bCacheEnabled && !CompiledEntries.IsEmpty())
	{
		if (ICache* Cache = TryGetCache())
		{
			TArray<FCachePutRequest> PutRequests;
			BuildPutsFromCompiledEntries(CompiledEntries, S.Plan.MissSodbKeyToCacheKey, PutRequests);
			DispatchDDCPuts(*Cache, PutRequests, PutOwner);
		}
	}

	// Step 3 (merge) + write: single write path. All-cached (IndicesToCompile empty) lands here too.
	TArray<FPSDBEntry> AllEntries = MoveTemp(CachedEntries);
	AllEntries.Append(MoveTemp(CompiledEntries));

	if (AllEntries.IsEmpty())
	{
		// An all-skipped job with no DDC hits still fails deliberately; no output PSDB is useful.
		UE_LOGF(LogASDTool, Error, "  No PSO entries to write for: %ls", *Job.OutputPath);
	}
	else if (!WritePSDBEntries(Job.OutputPath, EPSDBBackend::Sql, S.Metadata, AllEntries))
	{
		UE_LOGF(LogASDTool, Error, "  WritePSDBEntries failed: %ls", *Job.OutputPath);
	}
	else
	{
		S.bWriteOk   = true;
		S.NumWritten = AllEntries.Num();
		S.bIdentityOk = ASDCore::HashFileContents(Job.OutputPath, S.PSDBId, S.PSDBSize);
		if (!S.bIdentityOk)
		{
			UE_LOGF(LogASDTool, Error, "  Failed to hash uncompressed PSDB: %ls", *Job.OutputPath);
		}
		const int32 NumExpectedWritten = S.Plan.NumTotalPSOs - S.NumSkippedUnsupported;
		if (S.NumWritten < NumExpectedWritten)
		{
			S.bPartial = true;
			UE_LOGF(LogASDTool, Warning,
				"  PSDB is PARTIAL: wrote %d / %d expected PSO(s) (%d skipped unsupported, %d fatal failures) -- "
				"some entries were lost (DDC eviction, compile failure, or timeout). See above warnings for details.",
				S.NumWritten, NumExpectedWritten, S.NumSkippedUnsupported, S.NumFailed);
		}
		else if (S.NumSkippedUnsupported > 0)
		{
			UE_LOGF(LogASDTool, Display,
				"  PSDB omitted %d PSO(s) classified as unsupported by the compiler target.",
				S.NumSkippedUnsupported);
		}
		UE_LOGF(LogASDTool, Display, "  PSDB write done: %d PSO(s) -> %ls",
			AllEntries.Num(), *Job.OutputPath);
	}

	// Release this job's ref on the shared SODB + plan scratch. (The up-front cache in
	// CompilePSDBs keeps each SODB resident for the whole run; this is ref hygiene, not the
	// release point.)
	S.SODBEntries.Reset();
	S.Plan.CachedKeys.Empty();
	S.Plan.IndicesToCompile.Empty();
	S.Plan.MissSodbKeyToCacheKey.Empty();

	S.MergeSeconds = FPlatformTime::Seconds() - MergeStart;
}

// ================================================================================================
// DispatchCompileJob  --  kicks compile work on a dedicated thread, returns a task the pipeline
// wires into its graph. Branches on Config.DispatchMode internally -- local calls CompileLocal,
// UBA calls CompileUBA via UbaController. ON_SCOPE_EXIT guarantees completion on every path
// (exceptions, early returns), satisfying the always-complete contract the old IASDDispatcher
// required of its implementations.
// ================================================================================================

static UE::Tasks::TTask<FCompileDispatchResult> DispatchCompileJob(
	const FCompilePSDBPipelineConfig& Config,
	TSharedRef<const TArray<FSODBEntry>> SODBEntries,
	TArray<int32> IndicesToCompile,
	const ASDCore::FASDCompileJobItem& Job,
	const ASDCore::FApplicationDesc& AppDesc,
	uint64 ExpectedProfileVersion)
{
	using namespace UE::Tasks;
	TSharedRef<FCompileDispatchResult, ESPMode::ThreadSafe> Result =
		MakeShared<FCompileDispatchResult, ESPMode::ThreadSafe>();
	FTaskEvent Done{ UE_SOURCE_LOCATION };

	if (Config.DispatchMode == EDispatchMode::UBA)
	{
		IDistributedBuildController* Controller = Config.UbaController;
		// Controller reference is safe: the controller outlives the entire pipeline run.
		Async(EAsyncExecution::Thread,
			  [Controller, Result, Done, SODBEntries, IndicesToCompile = MoveTemp(IndicesToCompile), Job, AppDesc, ExpectedProfileVersion, Backend = Config.CompileBackend, BatchSize = Config.UbaBatchSize]() mutable
			{
				ON_SCOPE_EXIT { Done.Trigger(); };
				*Result = CompileUBA(
					*Controller, *SODBEntries, IndicesToCompile, Job, AppDesc,
					ExpectedProfileVersion, Backend, BatchSize);
			});
	}
	else
	{
		ECompileBackend Backend = Config.CompileBackend;
		Async(EAsyncExecution::Thread,
			  [Result, Done, SODBEntries, IndicesToCompile = MoveTemp(IndicesToCompile), Job, AppDesc, ExpectedProfileVersion, Backend]() mutable
			{
				ON_SCOPE_EXIT { Done.Trigger(); };
				*Result = CompileLocal(
					*SODBEntries, IndicesToCompile, Job, AppDesc,
					ExpectedProfileVersion, Backend);
			});
	}

	return Launch(UE_SOURCE_LOCATION, [Result] { return MoveTemp(*Result); }, Done);
}

// ================================================================================================
// Submit one job: plan on the calling thread, then build the job's full task tree
// (fetch || compile -> merge -> compress). All task kicking happens HERE -- the task bodies are
// pure processing. Returns false if planning failed (no tasks launched; reported in the summary).
// ================================================================================================
static bool SubmitJob(
	FJobState&                       S,
	const FApplicationDesc&      AppDesc,
	const FCompilePSDBPipelineConfig&Config,
	UE::Tasks::FPipe&                MergePipe,
	UE::DerivedData::FRequestOwner&  PutOwner)
{
	using namespace UE::Tasks;

	const FASDCompileJobItem& Job = *S.Job;

	IFileManager::Get().MakeDirectory(*FPaths::GetPath(Job.OutputPath), true);

	// Resolve the profile before planning. Query failure must fail the job; a successful zero is valid.
	uint64  ResolvedProfileVersion = 0;
	FString ProfileVersionError;
	if (!QueryApplicationProfileVersion(Job, AppDesc, ResolvedProfileVersion, ProfileVersionError))
	{
		UE_LOGF(LogASDTool, Error,
			"  Application profile version query FAILED for %ls / ABI %llu: %ls -- failing the job "
			"rather than stamping zero into a PSDB the runtime would reject.",
			*Job.AdapterFamily, Job.ABI, *ProfileVersionError);
		S.SODBEntries.Reset();
		return false;
	}

	UE_LOGF(LogASDTool, Display,
		"  Application profile version: %llu for %ls / ABI %llu",
		(unsigned long long)ResolvedProfileVersion, *Job.AdapterFamily, Job.ABI);

	// Step 1 (sync): compute keys + existence check on the pre-read shared SODB.
	if (!S.SODBEntries.IsValid() || !PlanCompileJob(Job, *S.SODBEntries, Config.bUseDDCCache, ResolvedProfileVersion, S.Plan))
	{
		S.SODBEntries.Reset();
		return false;
	}
	S.bPlanOk    = true;
	S.Metadata   = BuildJobMetadata(AppDesc, Job);
	S.Metadata.AppProfileVersion = ResolvedProfileVersion;

	S.SubmitTime = FPlatformTime::Seconds();

	// Steps 2a + 2b run concurrently: the DDC fetch and the dispatcher compile.
	S.FetchTask = LaunchFetch(S.Plan);

	S.CompileTask = S.Plan.IndicesToCompile.IsEmpty()
		? MakeCompletedTask<FCompileDispatchResult>()
		: DispatchCompileJob(Config, S.SODBEntries.ToSharedRef(), S.Plan.IndicesToCompile, Job, AppDesc, S.Metadata.AppProfileVersion);

	// Tiny timestamp tasks record per-stage wall durations the moment each input completes.
	// They are the merge prerequisites (chained on fetch/compile), so the merge -- and the
	// final summary -- reads settled values.
	FTask FetchTimed = Launch(UE_SOURCE_LOCATION,
		[&S] { S.FetchSeconds = FPlatformTime::Seconds() - S.SubmitTime; },
		Prerequisites(S.FetchTask));
	FTask CompileTimed = Launch(UE_SOURCE_LOCATION,
		[&S] { S.CompileSeconds = FPlatformTime::Seconds() - S.SubmitTime; },
		Prerequisites(S.CompileTask));

	// Step 3 + write, serialized on the merge pipe.
	S.MergeTask = MergePipe.Launch(UE_SOURCE_LOCATION,
		[&S, &PutOwner] { MergeAndWriteJob(S, PutOwner); },
		Prerequisites(FetchTimed, CompileTimed));

	// Step 4: compress node -- built up front like the rest of the tree, gated on the merge.
	// Compression runs via Kraken directly (always local, even under UBA dispatch -- the
	// uncompressed PSDB is on this machine's temp directory). Nops when compression is
	// disabled or the write failed.
	S.CompressTask = Launch(UE_SOURCE_LOCATION, [&S, &Config]
	{
		if (!S.bWriteOk)
		{
			return;
		}

		if (Config.bCompress)
		{
			const int64 ChunkSize = (Config.CompressChunkSizeMB > 0)
				? (int64)Config.CompressChunkSizeMB * 1024 * 1024
				: (int64)ASDCore::DefaultCompressChunkSizeMB * 1024 * 1024;
			S.bCompressOk = ASDCore::CompressFileInPlace(
				S.Job->OutputPath, ASDCore::PSDBCompressedMagic, ChunkSize);
			if (!S.bCompressOk)
			{
				UE_LOGF(LogASDTool, Warning,
					"  Compression failed for %ls (left uncompressed)", *S.Job->OutputPath);
			}
		}

		if (S.bCompressOk)
		{
			S.bCompressOk = ASDCore::HashFileContents(S.Job->OutputPath, S.ArtifactId, S.ArtifactSize);
			if (!S.bCompressOk)
			{
				UE_LOGF(LogASDTool, Error, "  Failed to hash published PSDB: %ls", *S.Job->OutputPath);
			}
		}
	}, Prerequisites(S.MergeTask));

	return true;
}

// ================================================================================================
// End-of-run summary table. Returns the number of failed jobs (the run's exit status).
// ================================================================================================
static int32 LogRunSummary(
	const TArray<TUniquePtr<FJobState>>& States,
	int32                                NumEmptyPSDBFailures,
	double                               PutWaitSeconds,
	double                               RunSeconds)
{
	int32 NumOk      = 0;
	int32 NumPartial = 0;
	int32 NumFailed  = 0;

	UE_LOGF(LogASDTool, Display, "");
	UE_LOGF(LogASDTool, Display, "=== CompilePSDBs Summary ===");
	UE_LOGF(LogASDTool, Display,
		"  %-4ls %-28ls %-14ls %-20ls %7ls %7ls %9ls %9ls %8ls %6ls %9ls %9ls %8ls",
		TEXT("Job"), TEXT("Family"), TEXT("ABI"), TEXT("SODB"),
		TEXT("PSOs"), TEXT("Hits"), TEXT("Compiled"), TEXT("Skipped"), TEXT("Written"),
		TEXT("OK"), TEXT("Fetch"), TEXT("Compile"), TEXT("Merge"));
	for (int32 i = 0; i < States.Num(); ++i)
	{
		const FJobState& S = *States[i];
		const bool bJobOk = S.bPlanOk && !S.bDispatchFailed && S.bWriteOk && S.bCompressOk && S.bIdentityOk;
		if (!bJobOk)         { ++NumFailed;  }
		else if (S.bPartial) { ++NumPartial; }
		else                 { ++NumOk;      }
		const TCHAR* Status = !bJobOk ? TEXT("FAIL") : S.bPartial ? TEXT("PART") : TEXT("OK");
		UE_LOGF(LogASDTool, Display,
			"  %-4d %-28ls %-14llu %-20ls %7d %7d %9d %9d %8d %6ls %8.1fs %8.1fs %7.1fs",
			i, *S.Job->AdapterFamily, S.Job->ABI, *S.Job->SODBName,
			S.Plan.NumTotalPSOs, S.Plan.NumHits, S.NumCompiled, S.NumSkippedUnsupported, S.NumWritten,
			Status,
			S.FetchSeconds, S.CompileSeconds, S.MergeSeconds);
	}
	if (NumEmptyPSDBFailures > 0)
	{
		UE_LOGF(LogASDTool, Display,
			"  empty.psdb: %d (AdapterFamily, ABI) pair(s) failed to produce one", NumEmptyPSDBFailures);
	}
	if (PutWaitSeconds > 0.05)
	{
		UE_LOGF(LogASDTool, Display,
			"  DDC.Put: drained in %.2fs (overlapped with the pipeline)", PutWaitSeconds);
	}
	UE_LOGF(LogASDTool, Display,
		"=== CompilePSDBs complete: %d succeeded, %d partial, %d failed in %.1fs ===",
		NumOk, NumPartial, NumFailed, RunSeconds);

	// PARTIAL means the written PSDB is missing entries beyond those classified as unsupported.
	// Expected unsupported skips are shown in the Skipped column and do not make the job partial.
	// An empty.psdb failure belongs to no single job, so it is counted separately and still fails the run.
	return NumFailed + NumEmptyPSDBFailures;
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
static int32 WriteEmptyPSDBs(
	const TArray<TUniquePtr<FJobState>>& States,
	TArray<ASDCore::FASDPSDBManifestEntry>& OutEntries)
{
	int32 NumFailed = 0;
	TSet<FString> SeenPairs;
	for (const TUniquePtr<FJobState>& State : States)
	{
		const FJobState& S = *State;
		// Match the manifest gate, including fatal dispatch failures.
		if (S.bDispatchFailed || !S.bWriteOk || !S.bCompressOk || !S.bIdentityOk)
		{
			continue;
		}

		bool bAlreadySeen = false;
		SeenPairs.Add(S.Job->AdapterFamily + TEXT("|") + LexToString(S.Job->ABI), &bAlreadySeen);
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
	}
	return NumFailed;
}

// ================================================================================================
// Public API -- Host-side PSDB compilation pipeline.
// ================================================================================================

int32 RunCompilePSDBPipeline(const FASDCompileJobList& JobList, FCompilePSDBPipelineConfig Config)
{
	GProfileVersionMismatch.store(false, std::memory_order_relaxed);
	using namespace UE::DerivedData;
	using namespace UE::Tasks;

	// UBA dispatch acquires its distributed-build controller here (unless the caller already
	// supplied one). All UBA/Horde plumbing lives behind AcquireUbaController (CompileUBA.cpp);
	// the command layer only sets DispatchMode = UBA.
	if (Config.DispatchMode == EDispatchMode::UBA && Config.UbaController == nullptr)
	{
		FString UbaError;
		Config.UbaController = AcquireUbaController(UbaError);
		if (!Config.UbaController)
		{
			UE_LOGF(LogASDTool, Error, "CompilePSDBs -UBA: %ls", *UbaError);
			return 1;
		}
	}

	const double RunStart    = FPlatformTime::Seconds();
	const int32  NumJobs     = JobList.Jobs.Num();
	const int32  MaxInFlight = Config.bSequential
		? 1
		: ((Config.MaxInFlight > 0) ? Config.MaxInFlight : MAX_int32);

	if (!ValidateCompileJobPaths(JobList, Config.bWriteEmptyPSDB))
	{
		return 1;
	}

	UE_LOGF(LogASDTool, Display,
		"CompilePSDBs: %d job(s), dispatch=%ls, compress=%d, max-in-flight=%ls%ls",
		NumJobs, DispatchModeToString(Config.DispatchMode), Config.bCompress ? 1 : 0,
		(MaxInFlight == MAX_int32) ? TEXT("unbounded") : *FString::Printf(TEXT("%d"), MaxInFlight),
		Config.bSequential ? TEXT(" (sequential)") : TEXT(""));

	// PutOwner outlives all merge tasks and is drained after the pipeline.
	FRequestOwner PutOwner(EPriority::Normal);

	// Serializes merge+write+put across jobs (see MergeAndWriteJob).
	FPipe MergePipe{ TEXT("ASDPSDBMerge") };

	TMap<FString, FIoHash> SODBIds;
	TMap<FString, TSharedPtr<const TArray<FSODBEntry>>> SODBCache = ReadAllSODBs(JobList, SODBIds);

	TArray<TUniquePtr<FJobState>> States;
	States.Reserve(NumJobs);
	for (int32 i = 0; i < NumJobs; ++i)
	{
		States.Add(MakeUnique<FJobState>());
	}

	// The main thread plans and submits; work runs on the task graph.
	TArray<int32> InFlight;   // submitted jobs whose merge has not yet been waited on
	for (int32 JobIndex = 0; JobIndex < NumJobs; ++JobIndex)
	{
		const FASDCompileJobItem& Job = JobList.Jobs[JobIndex];
		FJobState& S  = *States[JobIndex];
		S.Job         = &Job;
		S.SODBEntries = SODBCache.FindRef(Job.SODBPath);
		if (const FIoHash* SODBId = SODBIds.Find(Job.SODBPath))
		{
			S.SODBId = *SODBId;
		}

		// Bound in-flight memory by waiting for the oldest merge.
		while (InFlight.Num() >= MaxInFlight)
		{
			States[InFlight[0]]->MergeTask.Wait();
			InFlight.RemoveAt(0);
		}

		UE_LOGF(LogASDTool, Display, "=== Job %d/%d: %ls | ABI %llu | %ls ===",
			JobIndex + 1, NumJobs, *Job.AdapterFamily, Job.ABI, *Job.SODBName);

		if (!SubmitJob(S, JobList.AppDesc, Config, MergePipe, PutOwner))
		{
			continue;   // plan failed; reported in the summary
		}
		InFlight.Add(JobIndex);

		if (Config.bSequential)
		{
			// Strict serial debug mode: the full chain completes before the next job submits.
			S.CompressTask.Wait();
			InFlight.Reset();
		}
	}

	// Drain: wait the latest valid task node per job (CompressTask transitively waits merge
	// and compile, but if SubmitJob returned early after a partial launch, CompressTask may
	// not exist -- fall back to MergeTask then CompileTask to avoid dangling &S references).
	for (TUniquePtr<FJobState>& S : States)
	{
		if      (S->CompressTask.IsValid()) S->CompressTask.Wait();
		else if (S->MergeTask.IsValid())    S->MergeTask.Wait();
		else if (S->CompileTask.IsValid())  S->CompileTask.Wait();
	}

	const double PutWaitStart = FPlatformTime::Seconds();
	PutOwner.Wait();
	const double PutWaitSeconds = FPlatformTime::Seconds() - PutWaitStart;
	int32 NumEmptyPSDBFailures = 0;
	TArray<ASDCore::FASDPSDBManifestEntry> EmptyEntries;

	if (HasProfileVersionMismatch())
	{
		// Merge tasks may have written PSDB files; withhold the manifest and fail the run.
		UE_LOGF(LogASDTool, Error,
			"Application profile version mismatch detected during compilation; not publishing the PSDB manifest.");
		return LogRunSummary(States, NumEmptyPSDBFailures, PutWaitSeconds, FPlatformTime::Seconds() - RunStart) + 1;
	}

	// After the mismatch gate: a run that cannot publish must not leave a fresh empty.psdb behind.
	if (Config.bWriteEmptyPSDB)
	{
		NumEmptyPSDBFailures = WriteEmptyPSDBs(States, EmptyEntries);
	}

	// Write a manifest only when requested.
	if (!JobList.Jobs.IsEmpty() && !Config.ManifestPath.IsEmpty())
	{
		const FString ManifestPath = Config.ManifestPath;
		ASDCore::FASDPSDBManifest Manifest;
		Manifest.SourceBuild = Config.SourceBuild;
		Manifest.Identity = JobList.AppDesc;
		bool bManifestSODBIdSet = false;

		for (const TUniquePtr<FJobState>& State : States)
		{
			const FJobState& S = *State;
			if (S.bDispatchFailed || !S.bWriteOk || !S.bCompressOk || !S.bIdentityOk)
			{
				continue;
			}
			if (S.SODBId.IsZero())
			{
				UE_LOGF(LogASDTool, Error, "PSDB manifest entry has no valid SODB ID: %ls", *S.Job->OutputPath);
				return LogRunSummary(States, NumEmptyPSDBFailures, PutWaitSeconds, FPlatformTime::Seconds() - RunStart) + 1;
			}

			ASDCore::FASDPSDBManifestEntry& Entry = Manifest.Files.AddDefaulted_GetRef();
			Entry.AdapterFamily = S.Job->AdapterFamily;
			Entry.ABI = S.Job->ABI;
			// Store paths relative to the manifest so the client can resolve them from its URL.
			// MakePathRelativeTo strips the last component of its second argument, so it must be
			// given the manifest FILE path; passing the directory would make paths relative to
			// the manifest directory's parent.
			FString RelativePath = S.Job->OutputPath;
			if (!FPaths::MakePathRelativeTo(RelativePath, *ManifestPath))
			{
				UE_LOGF(LogASDTool, Error,
					"Could not make PSDB path '%ls' relative to manifest file '%ls'",
					*S.Job->OutputPath, *ManifestPath);
				return LogRunSummary(States, NumEmptyPSDBFailures, PutWaitSeconds, FPlatformTime::Seconds() - RunStart) + 1;
			}
			Entry.Path = RelativePath;
			Entry.Path.ReplaceInline(TEXT("\\"), TEXT("/"));
			Entry.ArtifactSize = S.ArtifactSize;
			Entry.ArtifactId = S.ArtifactId;
			Entry.PSDBSize = S.PSDBSize;
			Entry.PSDBId = S.PSDBId;
			if (!bManifestSODBIdSet)
			{
				Manifest.SODBId = S.SODBId;
				bManifestSODBIdSet = true;
			}
			else if (Manifest.SODBId != S.SODBId)
			{
				UE_LOGF(LogASDTool, Error, "PSDB manifest contains multiple source SODB IDs");
				return LogRunSummary(States, NumEmptyPSDBFailures, PutWaitSeconds, FPlatformTime::Seconds() - RunStart) + 1;
			}
		}

		for (ASDCore::FASDPSDBManifestEntry& EmptyEntry : EmptyEntries)
		{
			FString EmptyRelativePath = EmptyEntry.Path;
			if (!FPaths::MakePathRelativeTo(EmptyRelativePath, *ManifestPath))
			{
				UE_LOGF(LogASDTool, Error,
					"Could not make empty PSDB path '%ls' relative to manifest file '%ls'",
					*EmptyEntry.Path, *ManifestPath);
				return LogRunSummary(States, NumEmptyPSDBFailures, PutWaitSeconds, FPlatformTime::Seconds() - RunStart) + 1;
			}
			EmptyEntry.Path = EmptyRelativePath;
			EmptyEntry.Path.ReplaceInline(TEXT("\\"), TEXT("/"));
			Manifest.Files.Add(MoveTemp(EmptyEntry));
		}

		// A manifest with no entries carries a zero SODBId and is rejected by the client parser, so
		// publishing one would advertise an artifact set that cannot be consumed.
		if (Manifest.Files.IsEmpty() || !bManifestSODBIdSet)
		{
			UE_LOGF(LogASDTool, Error, "No PSDBs available to publish; not writing manifest: %ls", *ManifestPath);
			return LogRunSummary(States, NumEmptyPSDBFailures, PutWaitSeconds, FPlatformTime::Seconds() - RunStart) + 1;
		}

		FString ManifestError;
		if (!ASDCore::WriteASDPSDBManifest(ManifestPath, Manifest, ManifestError))
		{
			UE_LOGF(LogASDTool, Error, "Failed to write PSDB manifest: %ls", *ManifestError);
			return LogRunSummary(States, NumEmptyPSDBFailures, PutWaitSeconds, FPlatformTime::Seconds() - RunStart) + 1;
		}
		else
		{
			UE_LOGF(LogASDTool, Display, "Wrote PSDB manifest with %d file(s): %ls", Manifest.Files.Num(), *ManifestPath);
		}
	}

	return LogRunSummary(States, NumEmptyPSDBFailures, PutWaitSeconds, FPlatformTime::Seconds() - RunStart);
}

} // namespace ASDTool
