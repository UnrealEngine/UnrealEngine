// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "IO/IoHash.h"
#include "ASDUtils.h"   // ASDCore::FApplicationDesc
#include "ASDFiles/PSDBFile.h"

namespace ASDTool
{

struct FCompileOutcomeRecord;

//--------------------------------------------------------------------------------------------------
// Per-job result rules: decide whether a merged job is complete, partial or deterministically empty.
//--------------------------------------------------------------------------------------------------

struct FPSDBJobCounts
{
	int32 NumTotalPSOs = 0;
	int32 NumSkippedUnsupported = 0;
	int32 NumDeterministicOmitted = 0;  // MalformedInput and non-transient CompilerFailure
	int32 NumTransientFailed = 0;       // CompilerFailure with a transient HRESULT
	int32 NumCacheHits = 0;
	int32 NumCacheDecoded = 0;
	int32 NumCacheRecovered = 0;        // Hits not decoded that the recovery compile accounted for
	bool  bFatal = false;

	int32 GetExpectedWritten() const
	{
		return NumTotalPSOs - NumSkippedUnsupported - NumDeterministicOmitted;
	}

	// DDC hits that failed to fetch or decode and were not recompiled have no outcome record.
	int32 GetCacheShortfall() const
	{
		return FMath::Max(0, NumCacheHits - NumCacheDecoded - NumCacheRecovered);
	}
};

/** Adds failed outcomes to the transient and deterministic counts. Unsupported is counted by the report. */
void CountFailureOutcomes(TConstArrayView<FCompileOutcomeRecord> Outcomes, FPSDBJobCounts& InOutCounts);

/** Zero entries is a publishable result only when every PSO is unsupported or deterministically omitted. */
bool IsDeterministicEmptyResult(const FPSDBJobCounts& Counts, int32 NumEntries);

/** Transient failures, cache shortfall or unaccounted PSOs make a job partial, which withholds its group. */
bool IsPartialResult(const FPSDBJobCounts& Counts, int32 NumWritten);

//--------------------------------------------------------------------------------------------------
// Publication: seeds, immutable staging and the delta manifest for complete (family, ABI) groups.
//--------------------------------------------------------------------------------------------------

/** A finished compile job as publication sees it. */
struct FPSDBPublishJob
{
	FString AdapterFamily;
	uint64  ABI = 0;
	FIoHash CompileInputsId;
	FString CompilerVersion;
	FString OutputPath;        // Written PSDB, before staging
	FPSDBMetadata Metadata;    // Reused for the group's empty.psdb
	FIoHash SODBId;
	FIoHash PSDBId;
	int64   PSDBSize = 0;
	FIoHash ArtifactId;
	int64   ArtifactSize = 0;
	bool    bPublishable = false;
};

struct FPSDBPublishConfig
{
	FString ManifestPath;      // Delta manifest; its directory is the publish root
	FString OutputDir;         // Upper bound when removing emptied family/ABI directories
	FString SourceBuild;
	ASDCore::FApplicationDesc Identity;
	bool    bWriteEmptyPSDB = false;
};

struct FPSDBPublishResult
{
	int32 NumEmptyPSDBFailures = 0;
	bool  bSucceeded = false;
};

/** Publishes every group whose jobs are all publishable: writes seeds, stages outputs into
 *  PSDBData and writes the delta manifest. Fails on mixed CompileInputsIds within a group, when no
 *  group is publishable, or when staging or the manifest write fails. */
FPSDBPublishResult PublishCompletedJobs(TConstArrayView<FPSDBPublishJob> Jobs, const FPSDBPublishConfig& Config);

} // namespace ASDTool
