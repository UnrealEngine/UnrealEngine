// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "HAL/PlatformMemory.h"
#include "RHIDefinitions.h"
#include "ASDFiles/SODBFile.h"

namespace ASDTool
{
	enum class ECompileOutcome : uint8;

// Shared-memory SODB layout. Coordinator writes once, workers map read-only.
//
//   +-------------------------------------+ <- SharedBase
//   | FSODBSharedHeader (incl. counters)  |
//   +-------------------------------------+
//   | FSODBSharedDesc[NumEntries]         |
//   +-------------------------------------+
//   | blob region: keys, root sigs, DXBC, |
//   | input elements, graphics state      |
//   +-------------------------------------+
//
// Blob locations are byte offsets relative to SharedBase. Each worker rebuilds the per-PSO
// pipeline state stream into a local scratch buffer on demand, so the shared region holds
// raw materials only and never carries process-specific pointers.

inline constexpr uint32 SODB_SHARED_MAGIC   = 0x42444F53; // 'SODB' little-endian
inline constexpr uint32 SODB_SHARED_VERSION = 4;

// Assumed cache line for false-sharing avoidance on the mutable counters.
inline constexpr uint64 SODB_CACHELINE = 64;

// Bounded failure records. Unsupported skips are counted separately and are not recorded.
inline constexpr uint32 SODB_MAX_FAILURE_RECORDS = 1024;

// Layout is byte-controlled by explicit padding (_pad0, _pad[11]) and verified by the
// static_asserts at the bottom of this section. No #pragma pack needed.

// Per-failure record written by workers, read by the dispatcher after the queue drains.
struct FSODBSharedFailureRecord
{
	uint32 PSOIndex;   // Index into FSODBSharedDesc[]; matches SODB read order, stable across runs
	int32  HResult;    // The driver-side HRESULT returned by Compiler->CompilePipelineState
};

struct FSODBSharedHeader
{
	// ---- Immutable after producer publish (read-only by workers) ----
	uint32 Magic;            // SODB_SHARED_MAGIC
	uint32 FormatVersion;    // SODB_SHARED_VERSION -- bump on incompatible layout changes
	uint32 NumEntries;
	uint32 _pad0;
	uint64 TotalSize;        // Sanity check vs FSharedMemoryRegion::GetSize()
	uint64 DescTableOffset;  // Where FSODBSharedDesc[NumEntries] starts
	uint64 BlobBaseOffset;   // Start of blob region (descriptors point into it)

	// ---- Mutable counters (read/write by every worker via std::atomic_ref) ----
	// Each on its own cache line to avoid false sharing. Workers fetch_add(1) on NextIndex
	// to claim work; on completion they increment CompiledCount, SkippedUnsupportedCount, or FailedCount.
	alignas(SODB_CACHELINE) uint32 NextIndex;
	alignas(SODB_CACHELINE) uint32 CompiledCount;
	alignas(SODB_CACHELINE) uint32 FailedCount;
	alignas(SODB_CACHELINE) uint32 SkippedUnsupportedCount;

	// Workers fetch_add to claim a FailureRecords slot; >= MAX means "full, drop".
	alignas(SODB_CACHELINE) uint32 FailureSlotsClaimed;

	// Fixed-capacity drop buffer: workers claim slots via FailureSlotsClaimed; records beyond
	// SODB_MAX_FAILURE_RECORDS are silently dropped (no wrap-around, not a ring buffer).
	alignas(SODB_CACHELINE) FSODBSharedFailureRecord FailureRecords[SODB_MAX_FAILURE_RECORDS];
};

// One descriptor per PSO entry. All offsets are absolute byte offsets from SharedBase.
// 0/0 in an offset/size pair means the corresponding blob is absent for this entry.
struct FSODBSharedDesc
{
	uint32 Version;

	uint32 KeyOffset;
	uint32 KeySize;

	uint32 RootSigOffset;
	uint32 RootSigSize;

	// Per-stage DXBC. Indexed by EShaderFrequency. Compute entries populate SF_Compute only;
	// graphics entries populate VS/PS/GS/MS/AS as relevant.
	uint32 StageDXBCOffset[SF_NumStandardFrequencies];
	uint32 StageDXBCSize[SF_NumStandardFrequencies];

	// Graphics: array of FSODBSharedInputElement (no SemanticName -- worker re-stamps).
	uint32 InputElementOffset;
	uint32 NumInputElements;

	// Graphics: serialized FD3D12GraphicsPSOState (POD). Worker rebuilds the pipeline
	// state stream around it per PSO.
	uint32 GraphicsStateOffset;
	uint32 GraphicsStateSize;        // sizeof(FD3D12GraphicsPSOState) when present, 0 otherwise.

	uint8  bIsGraphics;
	// Tail pad keeps sizeof(FSODBSharedDesc) a multiple of 8. Update if members change.
	uint8  _pad[11];
};

// Pointer-free input element record. SemanticName is always "ATTRIBUTE" and is
// reattached by the worker from a process-local literal.
struct FSODBSharedInputElement
{
	uint32 SemanticIndex;
	uint32 Format;               // DXGI_FORMAT
	uint32 InputSlot;
	uint32 AlignedByteOffset;
	uint32 InputSlotClass;       // D3D12_INPUT_CLASSIFICATION
	uint32 InstanceDataStepRate;
};

static_assert(sizeof(FSODBSharedHeader) % 8 == 0, "FSODBSharedHeader must be 8-byte aligned");
static_assert(sizeof(FSODBSharedDesc) % 8 == 0, "FSODBSharedDesc must be 8-byte aligned");
static_assert(sizeof(FSODBSharedInputElement) == 24, "FSODBSharedInputElement layout must be stable");

// FSODBSharedRegionWriter -- coordinator-side: compute the required size, then serialize
// FSODBEntry[] into a mapped buffer.

class FSODBSharedRegionWriter
{
public:
	/** Compute the serialized size for the given Entries, or a subset by Indices. */
	static uint64 ComputeRequiredSize(const TArray<FSODBEntry>& Entries, TConstArrayView<int32> Indices);

	/** Write the subset of Entries selected by Indices into a mapped shared-memory buffer. */
	static bool SerializeSubset(const TArray<FSODBEntry>& Entries, TConstArrayView<int32> Indices,
		void* DestBuffer, uint64 DestSize);
};

// FSODBSharedView -- worker-side: thin read-only wrapper. Use BuildStreamForCompile to
// assemble a per-PSO stream into a worker-local scratch buffer just before the
// CompilePipelineState call.

class FSODBSharedView
{
public:
	FSODBSharedView() = default;

	/** Bind to an already-mapped region. Validates header magic + version. Returns false on bad data. */
	bool Open(void* MappedBase, uint64 MappedSize);

	int32 Num() const
	{
		return Header ? (int32)Header->NumEntries : 0;
	}

	/** Stable identity remains available when stream reconstruction fails. */
	TConstArrayView<uint8> GetGroupKey(int32 Index) const;

	/**
	 * Build a D3D12 pipeline state stream for entry [Index] into OutScratch (graphics:
	 * INPUT_LAYOUT points into OutInputElements). Both buffers must outlive the caller's
	 * CompilePipelineState call -- typical pattern reuses them across the compile loop.
	 * Also fills the PSO descriptor key via OutKeyData/OutKeySize (pointer into shared region).
	 * Returns false if the entry is malformed (missing required blobs).
	 */
	bool BuildStreamForCompile(
		int32 Index,
		TArray<uint8>& OutScratch,
		TArray<D3D12_INPUT_ELEMENT_DESC>& OutInputElements,
		const uint8*& OutKeyData,
		uint32& OutKeySize,
		uint32& OutVersion) const;

	// ---- Atomic dispatch counters (lock-free across worker processes) ----

	/** Atomically claim the next PSO index. Returns -1 once the queue is exhausted. */
	int32 ClaimNextIndex();

	/** Increment shared compiled, skipped, and failed counters. */
	void IncrementCompiled();
	void IncrementSkippedUnsupported();
	void IncrementFailed();

	/** Read shared progress counters (coordinator polls these). */
	uint32 GetCompiledCount() const;
	uint32 GetSkippedUnsupportedCount() const;
	uint32 GetFailedCount()   const;

	/** Record a fatal per-PSO failure. Records beyond the cap are dropped. */
	void RecordFailure(uint32 PSOIndex, int32 HResult);

	/** Bounded failure list. Compare returned count to GetFailedCount() to detect overflow. */
	uint32 GetFailureRecords(TArray<FSODBSharedFailureRecord>& OutRecords) const;

private:
	uint8*                         Base = nullptr;
	uint64                         Size = 0;
	FSODBSharedHeader*             Header = nullptr;
	const FSODBSharedDesc*         Descs = nullptr;
};

} // namespace ASDTool
