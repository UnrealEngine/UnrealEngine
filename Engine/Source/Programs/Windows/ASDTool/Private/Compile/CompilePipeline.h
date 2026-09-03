// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ASDFiles/SODBFile.h"
#include "ASDFiles/PSDBFile.h"

class IDistributedBuildController;
namespace ASDCore
{
	struct FApplicationDesc;
	struct FASDCompileJobItem;
	struct FASDCompileJobList;
}

namespace ASDTool
{

// What actually compiles each batch of PSOs. Applies to both local and UBA dispatch.
enum class ECompileBackend : uint8
{
	InProcess,   // our in-process compile worker (RunCompileLoop, loads the IHV plugin)
	Exe          // the external D3D12StateObjectCompiler.exe
};

// Where the compile workers run.
enum class EDispatchMode : uint8
{
	Local,   // spawn workers on this machine
	UBA      // dispatch workers to other machines via UBA
};

bool ParseCompileBackend(const FString& Text, ECompileBackend& OutBackend);
bool ParseDispatchMode(const FString& Text, EDispatchMode& OutMode);
const TCHAR* CompileBackendToString(ECompileBackend Backend);
const TCHAR* DispatchModeToString(EDispatchMode Mode);

struct FCompilePSDBPipelineConfig
{
	ECompileBackend CompileBackend = ECompileBackend::InProcess;
	EDispatchMode   DispatchMode   = EDispatchMode::UBA;

	IDistributedBuildController* UbaController = nullptr;
	int32          UbaBatchSize = 256;

	bool  bCompress = true;
	int32 CompressChunkSizeMB = 0;
	bool  bUseDDCCache = false;
	bool  bWriteEmptyPSDB = false;
	FString ManifestPath;
	FString SourceBuild;

	int32 MaxInFlight = 0;
	bool  bSequential = false;
	bool  bDebug      = false;
};

/** Result of one job's compile dispatch.
 *  Counts are per-PSO. The Exe backend does not report per-PSO outcomes. */
struct FCompileDispatchResult
{
	TArray<FPSDBEntry> Entries;
	int32              NumSkippedUnsupported = 0;
	int32              NumFailed             = 0;

	/** A fatal compile or dispatch infrastructure error occurred. The job must not publish a
	 *  PSDB assembled only from DDC hits. */
	bool               bDispatchFailed       = false;
};

int32 RunCompilePSDBPipeline(
	const ASDCore::FASDCompileJobList& JobList,
	FCompilePSDBPipelineConfig Config);

// Acquire (load module + find + initialize) the UBA distributed-build controller
IDistributedBuildController* AcquireUbaController(FString& OutError);

void ReportProfileVersionMismatch(uint64 ShardVersion, uint64 ExpectedVersion, const FString& ShardPath);
bool HasProfileVersionMismatch();

FCompileDispatchResult CompileLocal(
	const TArray<FSODBEntry>&              SODBEntries,
	TConstArrayView<int32>                 IndicesToCompile,
	const ASDCore::FASDCompileJobItem&     Job,
	const ASDCore::FApplicationDesc&       Common,
	uint64                                 ExpectedProfileVersion,
	ECompileBackend                        Backend);

FCompileDispatchResult CompileUBA(
	IDistributedBuildController&           Controller,
	const TArray<FSODBEntry>&              SODBEntries,
	TConstArrayView<int32>                 IndicesToCompile,
	const ASDCore::FASDCompileJobItem&     Job,
	const ASDCore::FApplicationDesc&       Common,
	uint64                                 ExpectedProfileVersion,
	ECompileBackend                        Backend,
	int32                                  BatchSize);

} // namespace ASDTool
