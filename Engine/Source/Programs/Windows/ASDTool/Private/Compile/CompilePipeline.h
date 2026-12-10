// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "ASDFiles/SODBFile.h"
#include "ASDFiles/PSDBFile.h"
#include "ASDCompression.h"
#include "Compile/CompileProtocol.h"
#include "Setup/ASDCompileJobList.h"
#include "Tasks/Task.h"
#include "Utils/ASDShaderIndex.h"

class IDistributedBuildController;
namespace ASDCore
{
	struct FApplicationDesc;
	struct FASDCompileJobItem;
	struct FASDCompileJobList;
}

namespace ASDTool
{

// Local compiler selection. UBA supports only the in-process compile worker.
enum class ECompileBackend : uint8
{
	InProcess,   // our in-process compile worker (RunCompileLoop, loads the IHV plugin)
	// Compatibility-testing backend only; not used for production compilation. It requires exact output membership.
	Exe          // external D3D12StateObjectCompiler.exe; incomplete output is fatal, never PART
};

// Where the compile workers run.
enum class EDispatchMode : uint8
{
	Local,   // spawn workers on this machine
	UBA      // dispatch workers to other machines via UBA
};

bool ParseCompileBackend(const FString& Text, ECompileBackend& OutBackend);
const TCHAR* DispatchModeToString(EDispatchMode Mode);

struct FCompilePSDBPipelineConfig
{
	ECompileBackend CompileBackend = ECompileBackend::InProcess;
	EDispatchMode   DispatchMode   = EDispatchMode::UBA;

	// Optional injected controller. When set for UBA, ASDTool initializes it unless the caller marks it pre-initialized.
	// Set bUbaControllerAlreadyInitialized when the injector owns initialization; there is no interface state query.
	IDistributedBuildController* UbaController = nullptr;
	bool bUbaControllerAlreadyInitialized = false;
	int32          UbaBatchSize = 256;

	bool  bCompress = true;
	// Write PSDBs with EPSDBValueLayout::Grouped so similar shader binaries compress together.
	bool  bGroupPSDBValues = false;
	bool  bUBAShardsInMemory = true;
	ASDCore::ECompressRecipe CompressRecipe = ASDCore::ECompressRecipe::NormalSingleThreaded;
	int32 CompressChunkSizeMB = 0;
	bool  bUseDDCCache = false;
	bool  bDDCFetchOnly = false;
	ASDCore::EPSDBDelivery Delivery = ASDCore::EPSDBDelivery::File;
	FString ManifestPath;      // Empty with bPerLibrary
	FString OutputDir;
	// Jobs belong to libraries under <OutputDir>/<SODB name>/; each library publishes its own manifest there.
	bool  bPerLibrary = false;
	FString SourceBuild;
	FString TempRoot;
	// A clean run deletes its intermediates; this keeps the per-group compile reports.
	bool  bKeepReports = false;

	bool  bSequential = false;
	// Serialize merge and compression separately. This does not bound queued result memory.
	bool  bSerialMergeAndCompression = false;
	// Allow concurrent disk writes instead of using the serial WritePipe.
	bool  bParallelDiskWrite = false;

	// Install-on-demand libraries by name (the SODB name), from -LibraryAssignment=. Their jobs publish the merged
	// entries as one blob per shader group in an install-on-demand container (kind ondemand in the library's
	// manifest) instead of a PSDB file. Empty: every library publishes a PSDB file.
	TMap<FString, ShaderIndex::FLibraryAssignment> OnDemandLibraries;
};

/** Result of one job's compile dispatch.
 *  Counts are per-PSO. The Exe compatibility-testing backend does not report per-PSO outcomes;
 *  incomplete output is intentionally fatal rather than publishable as PART. */
struct FCompileDispatchResult
{
	// Authoritative counts and fatal status; fatal jobs must not publish even DDC-only output.
	FCompileReport Report;
	TArray<FPSDBEntry> Entries;

	// Exactly one representation may contain results: Entries, ShardPSDBPaths, or ShardPSDBBytes.
	// Host deletes UbaTempDir after all jobs drain.
	FString            UbaTempDir;
	TArray<FString>    ShardPSDBPaths;
	TArray<TArray<uint8>> ShardPSDBBytes;
};

void MarkCompileReportFatal(FCompileReport& Report, const FString& Stage, const FString& Error);

int32 RunCompilePSDBPipeline(
	const ASDCore::FASDCompileJobList& JobList,
	FCompilePSDBPipelineConfig Config);

/** Inputs for removing a run's intermediates. All paths are absolute. */
struct FCompileCleanupRequest
{
	TArray<FString> JobOutputPaths; // Jobs whose folders may go (published groups); reports sit next to it in <family>/<abi>/
	FString OutputRoot;             // Nothing outside it is touched
	FString TempRoot;               // Run temp root; ignored unless under OutputRoot
	FString PublishRoot;            // Directory of manifest.json; never removed, nor is its PSDBData/
	bool    bKeepReports = false;
};

struct FCompileCleanupResult
{
	int32 NumRemovedDirectories = 0;
	int32 NumRemovedReports = 0;
	int32 NumKeptDirectories = 0;   // Kept for their own files (reports or unexpected files); ancestors not counted
};

/** Delete the listed jobs' compile reports (unless kept), then remove their folders and the temp tree
 *  bottom-up, a folder only once it is empty, so an unexpected file stops removal instead of being
 *  lost. Folders of unlisted jobs are not touched. Never fails: problems are logged. */
FCompileCleanupResult RemoveCompileIntermediates(const FCompileCleanupRequest& Request);

/** End-of-run state that decides whether published groups' job folders may be removed. Failed and
 *  withheld groups always keep theirs. */
struct FCompileRunOutcome
{
	int32 NumManifestFailures = 0;   // Includes staging conflicts and missing outputs (publish fails as a whole)
	bool  bHasManifestPath = false;  // False keeps everything: no publish root to protect
};

/** True when published groups' job folders may be removed; otherwise OutSkipReason says why every job
 *  folder is kept. */
bool ShouldRemoveCompileIntermediates(const FCompileRunOutcome& Outcome, FString& OutSkipReason);

// Acquire (load module + find + initialize) the UBA distributed-build controller
IDistributedBuildController* AcquireUbaController(FString& OutError);

void ReportProfileVersionMismatch(uint64 ShardVersion, uint64 ExpectedVersion, const FString& ShardPath);
bool HasProfileVersionMismatch();

/** Options for one compile dispatch, shared by the local and UBA paths. */
struct FCompileOptions
{
	FString TempRoot;
	int32 JobIndex = INDEX_NONE;
	// Separates concurrent passes' temp directories and reports. Empty selects the primary pass.
	FString PassName;

	// Local only. UBA checks the profile version when merging shards.
	uint64 ExpectedProfileVersion = 0;
	ECompileBackend Backend = ECompileBackend::InProcess;

	// UBA only.
	bool bShardsInMemory = true;
};

/** Per-job, per-pass temp directory for a compile backend under the run-owned temp root. */
FString MakeCompileTempDirectory(const FCompileOptions& Options, const ASDCore::FASDCompileJobItem& Job, const TCHAR* BackendName);

/** Per-pass report path, separate from the authoritative merged job report. */
FString MakeCompileReportPath(const FString& OutputPath, const FString& PassName = FString());

FCompileDispatchResult CompileLocal(
	const TArray<FSODBEntry>&              SODBEntries,
	TConstArrayView<int32>                 IndicesToCompile,
	const ASDCore::FASDCompileJobItem&     Job,
	const ASDCore::FApplicationDesc&       Common,
	const FCompileOptions&                 Options);

UE::Tasks::TTask<FCompileDispatchResult> CompileUBA(
	IDistributedBuildController&           Controller,
	const TArray<FSODBEntry>&              SODBEntries,
	TConstArrayView<int32>                 IndicesToCompile,
	const ASDCore::FASDCompileJobItem&     Job,
	const ASDCore::FApplicationDesc&       Common,
	const FCompileOptions&                 Options,
	const FSharedSODBSplit&                SharedSplit);

} // namespace ASDTool
