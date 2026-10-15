// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Utils/ASDD3D12Utils.h"   // pulls d3d12.h, d3dx12.h, d3d12compiler.h, etc.
#include "Containers/UnrealString.h"

namespace ASDCore
{
	struct FApplicationDesc;
	struct FASDCompileJobItem;
}

namespace ASDTool
{

//--------------------------------------------------------------------------------------------------
// Compile kernel -- the layer that drives FCompilerContext: a pluggable PSO source, the compile
// loop, and the end-to-end setup/teardown wrapper. Shared by the debug command (CompilePSO.cpp)
// and the spawned worker (CompileWorker.cpp).
//--------------------------------------------------------------------------------------------------

/** One PSO to compile. Both GroupKey (pKey/KeySize) and StreamDesc
 *  (pPipelineStateSubobjectStream/SizeInBytes) point into storage owned by the source
 *  implementation and remain valid until the source's Next() is called again. */
struct FCompileItem
{
	D3D12_COMPILER_CACHE_GROUP_KEY   GroupKey   = {};
	D3D12_PIPELINE_STATE_STREAM_DESC StreamDesc = {};
	uint32 Version   = 0;
	int32  SourceIndex = INDEX_NONE; // for failure reporting
};

/** Abstract source of PSOs for the compile loop. The generic in-memory FArrayItemSource lives here;
 *  transport-specific sources (e.g. the worker's shared-memory source) live with their consumer. */
class ICompileItemSource
{
public:
	virtual ~ICompileItemSource() = default;

	/** Fill Out with the next PSO to compile. Returns false when the source is exhausted.
	 *  GroupKey and StreamDesc pointers in Out reference internal storage that stays valid
	 *  until the next call to Next(). */
	virtual bool Next(FCompileItem& Out) = 0;
};

// Forward declaration for the in-memory source.
struct FSODBEntry;

/** Iterates over a TArray<FSODBEntry> by index list. Used by the worker's file mode and the
 *  compilepso debug command. Pointers in the returned FCompileItem reference the original storage. */
class FArrayItemSource : public ICompileItemSource
{
public:
	FArrayItemSource(const TArray<FSODBEntry>& InEntries, TConstArrayView<int32> InIndices);
	virtual bool Next(FCompileItem& Out) override;

private:
	const TArray<FSODBEntry>& Entries;
	TArray<int32>             Indices;
	int32                     Cursor = 0;
};


/** Per-PSO outcomes from the InProcess compiler; Exe does not report this classification. */
enum class ECompileOutcome : uint8
{
	Succeeded,
	/** The compiler returned E_INVALIDARG; currently treated as an unsupported target feature. */
	SkippedUnsupported,
	/** ASD could not produce a usable PSO stream; the affected PSO is omitted deterministically. */
	MalformedInput,
	/** A compiler-rejected PSO is omitted deterministically unless its HRESULT is transient. */
	CompilerFailure
};

/** Rejects unknown or absent tokens; report readers use this to detect worker version skew. */
bool TryParseCompileOutcome(const FString& Token, ECompileOutcome& OutOutcome);

/** Returns true for compiler HRESULTs that should be retried on a later run. */
bool IsTransientCompileHResult(int32 Hr);

/** Stable token for compile report serialization. */
const TCHAR* CompileOutcomeToString(ECompileOutcome Outcome);

/** Aggregate result of a compile loop pass. */
struct FCompileLoopStats
{
	int32 NumOk                 = 0;
	/** Expected, non-fatal. Excluded from the PSDB but not a job failure. */
	int32 NumSkippedUnsupported = 0;
	/** ASD-side stream construction failures; these PSOs are omitted deterministically. */
	int32 NumMalformed          = 0;
	/** Compiler-rejected PSOs, including transient HRESULTs classified by the host. */
	int32 NumFailed             = 0;

	/** Returns malformed and compiler-failed PSO counts, not job-level fatal failures. */
	int32 NumOmitted() const { return NumMalformed + NumFailed; }
};

/** Set up the in-process compiler and run the compile loop end to end:
 *    1. Ensure the parent directory of OutputPSDBPath exists.
 *    2. Locate the AgilitySDK compiler DLL + initialize the compiler session targeting
 *       (Job.PluginDLL, Job.AdapterFamily, Job.ABI), writing compiled PSOs to OutputPSDBPath.
 *    3. (bDebug) Initialize the D3D12 debug layer and run each stream through it.
 *    4. Consume items from Source and call CompilePipelineState for each.
 *    5. Shut the compiler session down. The caller owns PSDB finalization/capture.
 *
 *  OnResult is invoked per PSO for caller-specific side effects (e.g. shared counter
 *  updates in worker mode). It receives the raw HRESULT plus the classified outcome, because
 *  the HRESULT alone cannot distinguish an unsupported shader from a malformed stream.
 *  The returned FCompileLoopStats provides aggregate tallies.
 *
 *  On setup failure, OutError is set and zeroed statistics are returned without running the loop.
 *  No file finalization is performed here; call FinalizeCompiledPSDB before capture. */
FCompileLoopStats RunCompileLoop(
	ICompileItemSource&                           Source,
	const ASDCore::FASDCompileJobItem&            Job,
	const ASDCore::FApplicationDesc&              AppDesc,
	const FString&                                OutputPSDBPath,
	TFunctionRef<void(int32 SourceIndex, HRESULT CompileHr, ECompileOutcome Outcome)> OnResult,
	bool                                          bDebug,
	FString&                                      OutError);

/** Ask the IHV compiler which application profile version it resolves for this job's target and
 *  application identity. Queries the compiler factory directly -- nothing is compiled and no PSDB
 *  is touched, so this is safe to call even when every PSO came from the cache.
 *
 *  The value must be stamped into the PSDB: at load time the runtime compares the PSDB's stored
 *  profile version against the one the driver resolves in the game process, and rejects the
 *  database when the major versions differ.
 *
 *  Zero is a legitimate result -- it means the driver ships no profile for this application.
 *  Returns false only when the compiler could not be queried at all, in which case OutError is
 *  set and OutProfileVersion is left at zero.
 *
 *  When OutCompilerVersion is non-null it receives the adapter family's compiler version, which
 *  is stamped into the PSDB compiler_id row, or 0 when the plugin cannot report it. */
bool QueryApplicationProfileVersion(
	const ASDCore::FASDCompileJobItem&            Job,
	const ASDCore::FApplicationDesc&              AppDesc,
	uint64&                                       OutProfileVersion,
	FString&                                      OutError,
	uint64*                                       OutCompilerVersion = nullptr);

};
