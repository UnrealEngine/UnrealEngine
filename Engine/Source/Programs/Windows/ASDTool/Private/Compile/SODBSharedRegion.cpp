// Copyright Epic Games, Inc. All Rights Reserved.

#include "SODBSharedRegion.h"

#include "Utils/ASDD3D12Utils.h"
#include "Commands/ASDToolCommands.h"

#include <atomic>

namespace ASDTool
{

// atomic_ref<uint32> must be lock-free and the field must satisfy required_alignment, else
// cross-process IPC deadlocks (per-process locks would not be shared).
static_assert(std::atomic_ref<uint32>::is_always_lock_free,
	"std::atomic_ref<uint32> must be lock-free for cross-process IPC");
static_assert(alignof(decltype(FSODBSharedHeader::NextIndex)) >= std::atomic_ref<uint32>::required_alignment,
	"FSODBSharedHeader atomic field alignment must satisfy std::atomic_ref<uint32>::required_alignment");

//--------------------------------------------------------------------------------------------------
// Helpers
//--------------------------------------------------------------------------------------------------

static constexpr uint64 SODB_BLOB_ALIGNMENT = 8;

static uint64 AlignUp64(uint64 Value, uint64 Alignment)
{
	return (Value + Alignment - 1) & ~(Alignment - 1);
}

//--------------------------------------------------------------------------------------------------
// FSODBSharedRegionWriter
//--------------------------------------------------------------------------------------------------

uint64 FSODBSharedRegionWriter::ComputeRequiredSize(const TArray<FSODBEntry>& Entries, TConstArrayView<int32> Indices)
{
	if (Indices.IsEmpty())
	{
		return 0;
	}

	const uint64 HeaderBytes    = sizeof(FSODBSharedHeader);
	const uint64 DescTableBytes = sizeof(FSODBSharedDesc) * (uint64)Indices.Num();

	uint64 BlobBytes = 0;

	auto AddAligned = [&BlobBytes](uint64 N)
	{
		if (N > 0)
		{
			BlobBytes = AlignUp64(BlobBytes, SODB_BLOB_ALIGNMENT);
			BlobBytes += N;
		}
	};

	for (int32 Idx : Indices)
	{
		const FSODBEntry& Entry = Entries[Idx];
		AddAligned((uint64)Entry.Key.Num());
		AddAligned((uint64)Entry.RootSigData.Num());

		for (int32 Stage = 0; Stage < SF_NumStandardFrequencies; ++Stage)
		{
			AddAligned((uint64)Entry.StageDXBC[Stage].Num());
		}

		if (Entry.bIsGraphics)
		{
			AddAligned((uint64)Entry.InputElements.Num() * sizeof(FSODBSharedInputElement));
			AddAligned(sizeof(FD3D12GraphicsPSOState));
		}
	}

	return AlignUp64(HeaderBytes + DescTableBytes, SODB_BLOB_ALIGNMENT) + BlobBytes;
}

bool FSODBSharedRegionWriter::SerializeSubset(
	const TArray<FSODBEntry>&     Entries,
	TConstArrayView<int32>        Indices,
	void*                         DestBuffer,
	uint64                        DestSize)
{
	if (Indices.IsEmpty())
	{
		// Zero-entry region is valid -- workers immediately drain.
		FMemory::Memzero(DestBuffer, DestSize);
		return true;
	}

	const uint64 SubsetSize = ComputeRequiredSize(Entries, Indices);
	if (DestSize < SubsetSize)
	{
		UE_LOGF(LogASDTool, Error,
			"FSODBSharedRegionWriter::SerializeSubset: dest buffer too small (%llu < %llu).",
			(unsigned long long)DestSize, (unsigned long long)SubsetSize);
		return false;
	}

	uint8* const Base = static_cast<uint8*>(DestBuffer);
	FMemory::Memzero(Base, DestSize);

	FSODBSharedHeader* Header = reinterpret_cast<FSODBSharedHeader*>(Base);
	Header->Magic           = SODB_SHARED_MAGIC;
	Header->FormatVersion   = SODB_SHARED_VERSION;
	Header->NumEntries      = (uint32)Indices.Num();
	Header->TotalSize       = DestSize;
	Header->DescTableOffset = sizeof(FSODBSharedHeader);
	Header->BlobBaseOffset  = AlignUp64(
		Header->DescTableOffset + sizeof(FSODBSharedDesc) * (uint64)Indices.Num(),
		SODB_BLOB_ALIGNMENT);

	FSODBSharedDesc* Descs = reinterpret_cast<FSODBSharedDesc*>(Base + Header->DescTableOffset);

	uint64 BlobCursor = Header->BlobBaseOffset;
	bool bBlobOffsetOverflow = false;

	// AppendBlob returns a uint32 offset. If BlobCursor exceeds 4 GiB the cast truncates and
	// all subsequent offsets are wrong. Detect this explicitly so it surfaces in all build
	// configs (check() is compiled out in shipping; an error log + graceful fail is not).
	auto AppendBlob = [&](const void* Src, uint64 Size) -> uint32
	{
		if (!Src || Size == 0)
		{
			return 0;
		}
		BlobCursor = AlignUp64(BlobCursor, SODB_BLOB_ALIGNMENT);
		check(BlobCursor + Size <= DestSize);
		if (BlobCursor > (uint64)TNumericLimits<uint32>::Max())
		{
			UE_LOGF(LogASDTool, Error,
				"SODB shared region exceeds the 4 GiB offset limit (BlobCursor=%llu) -- "
				"shared-memory transport cannot handle this SODB. Use file-mode transport instead.",
				(unsigned long long)BlobCursor);
			bBlobOffsetOverflow = true;
			return 0; // skip the Memcpy -- do not write with a truncated/wrapped offset
		}
		FMemory::Memcpy(Base + BlobCursor, Src, (SIZE_T)Size);
		const uint32 Offset = (uint32)BlobCursor;
		BlobCursor += Size;
		return Offset;
	};

	for (int32 Index = 0; Index < Indices.Num(); ++Index)
	{
		const int32      Idx   = Indices[Index];
		const FSODBEntry& Entry = Entries[Idx];
		FSODBSharedDesc&  Desc  = Descs[Index];

		Desc.Version     = Entry.Version;
		Desc.bIsGraphics = Entry.bIsGraphics ? 1 : 0;

		Desc.KeySize = (uint32)Entry.Key.Num();
		Desc.KeyOffset = AppendBlob(Entry.Key.GetData(), Entry.Key.Num());

		Desc.RootSigSize = (uint32)Entry.RootSigData.Num();
		Desc.RootSigOffset = AppendBlob(Entry.RootSigData.GetData(), Entry.RootSigData.Num());

		for (int32 Stage = 0; Stage < SF_NumStandardFrequencies; ++Stage)
		{
			const TArray<uint8>& DXBC = Entry.StageDXBC[Stage];
			Desc.StageDXBCSize[Stage] = (uint32)DXBC.Num();
			Desc.StageDXBCOffset[Stage] = AppendBlob(DXBC.GetData(), DXBC.Num());
		}

		if (Entry.bIsGraphics)
		{
			const int32 NumElems = Entry.InputElements.Num();
			Desc.NumInputElements = (uint32)NumElems;
			if (NumElems > 0)
			{
				const uint64 ElemBytes = (uint64)NumElems * sizeof(FSODBSharedInputElement);
				BlobCursor = AlignUp64(BlobCursor, SODB_BLOB_ALIGNMENT);
				check(BlobCursor + ElemBytes <= DestSize);
				Desc.InputElementOffset = (uint32)BlobCursor;
				FSODBSharedInputElement* Out = reinterpret_cast<FSODBSharedInputElement*>(Base + BlobCursor);
				for (int32 ElemIndex = 0; ElemIndex < NumElems; ++ElemIndex)
				{
					const D3D12_INPUT_ELEMENT_DESC& In = Entry.InputElements[ElemIndex];
					Out[ElemIndex].SemanticIndex        = In.SemanticIndex;
					Out[ElemIndex].Format               = (uint32)In.Format;
					Out[ElemIndex].InputSlot            = In.InputSlot;
					Out[ElemIndex].AlignedByteOffset    = In.AlignedByteOffset;
					Out[ElemIndex].InputSlotClass       = (uint32)In.InputSlotClass;
					Out[ElemIndex].InstanceDataStepRate = In.InstanceDataStepRate;
				}
				BlobCursor += ElemBytes;
			}

			Desc.GraphicsStateSize   = (uint32)sizeof(FD3D12GraphicsPSOState);
			Desc.GraphicsStateOffset = AppendBlob(&Entry.GraphicsState, sizeof(FD3D12GraphicsPSOState));
		}
	}

	check(BlobCursor <= DestSize);
	return !bBlobOffsetOverflow;
}

//--------------------------------------------------------------------------------------------------
// FSODBSharedView
//--------------------------------------------------------------------------------------------------

bool FSODBSharedView::Open(void* MappedBase, uint64 MappedSize)
{
	if (!MappedBase || MappedSize < sizeof(FSODBSharedHeader))
	{
		UE_LOGF(LogASDTool, Error, "FSODBSharedView::Open: invalid base / size.");
		return false;
	}

	FSODBSharedHeader* HeaderCandidate = static_cast<FSODBSharedHeader*>(MappedBase);
	if (HeaderCandidate->Magic != SODB_SHARED_MAGIC)
	{
		UE_LOGF(LogASDTool, Error, "FSODBSharedView::Open: bad magic 0x%08X (expected 0x%08X).",
			HeaderCandidate->Magic, SODB_SHARED_MAGIC);
		return false;
	}
	if (HeaderCandidate->FormatVersion != SODB_SHARED_VERSION)
	{
		UE_LOGF(LogASDTool, Error, "FSODBSharedView::Open: format version %u, expected %u.",
			HeaderCandidate->FormatVersion, SODB_SHARED_VERSION);
		return false;
	}
	if (HeaderCandidate->TotalSize > MappedSize)
	{
		UE_LOGF(LogASDTool, Error, "FSODBSharedView::Open: TotalSize %llu > mapped size %llu.",
			(unsigned long long)HeaderCandidate->TotalSize, (unsigned long long)MappedSize);
		return false;
	}

	if (HeaderCandidate->NumEntries > MAX_int32
		|| HeaderCandidate->DescTableOffset > HeaderCandidate->TotalSize
		|| static_cast<uint64>(HeaderCandidate->NumEntries) * sizeof(FSODBSharedDesc) > HeaderCandidate->TotalSize - HeaderCandidate->DescTableOffset)
	{
		UE_LOGF(LogASDTool, Error, "FSODBSharedView::Open: descriptor table is outside the shared region.");
		return false;
	}

	Base   = static_cast<uint8*>(MappedBase);
	Size   = MappedSize;
	Header = HeaderCandidate;
	Descs  = reinterpret_cast<const FSODBSharedDesc*>(Base + Header->DescTableOffset);
	return true;
}

TConstArrayView<uint8> FSODBSharedView::GetGroupKey(int32 Index) const
{
	if (!Header || Index < 0 || static_cast<uint32>(Index) >= Header->NumEntries)
	{
		return {};
	}
	const FSODBSharedDesc& Desc = Descs[Index];
	if (Desc.KeySize == 0 || Desc.KeySize > MAX_int32
		|| Desc.KeyOffset > Header->TotalSize || Desc.KeySize > Header->TotalSize - Desc.KeyOffset)
	{
		return {};
	}
	return MakeArrayView(Base + Desc.KeyOffset, static_cast<int32>(Desc.KeySize));
}

int32 FSODBSharedView::ClaimNextIndex()
{
	if (!Header)
	{
		return -1;
	}
	std::atomic_ref<uint32> NextIndex(Header->NextIndex);
	// relaxed is sufficient: the claim only needs atomicity, not ordering -- each worker
	// claims a disjoint PSO index and (later) a disjoint failure slot.
	const uint32 Idx = NextIndex.fetch_add(1, std::memory_order_relaxed);
	return (Idx < Header->NumEntries) ? (int32)Idx : -1;
}

void FSODBSharedView::IncrementCompiled()
{
	if (!Header)
	{
		return;
	}
	std::atomic_ref<uint32> Counter(Header->CompiledCount);
	Counter.fetch_add(1, std::memory_order_relaxed);
}

void FSODBSharedView::IncrementSkippedUnsupported()
{
	if (!Header)
	{
		return;
	}
	std::atomic_ref<uint32> Counter(Header->SkippedUnsupportedCount);
	Counter.fetch_add(1, std::memory_order_relaxed);
}

void FSODBSharedView::IncrementFailed()
{
	if (!Header)
	{
		return;
	}
	std::atomic_ref<uint32> Counter(Header->FailedCount);
	Counter.fetch_add(1, std::memory_order_relaxed);
}

uint32 FSODBSharedView::GetCompiledCount() const
{
	if (!Header)
	{
		return 0;
	}
	std::atomic_ref<uint32> Counter(Header->CompiledCount);
	return Counter.load(std::memory_order_relaxed);
}

uint32 FSODBSharedView::GetSkippedUnsupportedCount() const
{
	if (!Header)
	{
		return 0;
	}
	std::atomic_ref<uint32> Counter(Header->SkippedUnsupportedCount);
	return Counter.load(std::memory_order_relaxed);
}

uint32 FSODBSharedView::GetFailedCount() const
{
	if (!Header)
	{
		return 0;
	}
	std::atomic_ref<uint32> Counter(Header->FailedCount);
	return Counter.load(std::memory_order_relaxed);
}

void FSODBSharedView::RecordFailure(uint32 PSOIndex, int32 HResult)
{
	if (!Header)
	{
		return;
	}
	std::atomic_ref<uint32> SlotsClaimed(Header->FailureSlotsClaimed);
	const uint32 Slot = SlotsClaimed.fetch_add(1, std::memory_order_relaxed);
	if (Slot < SODB_MAX_FAILURE_RECORDS)
	{
		// Per-slot non-atomic write is safe: each slot index is claimed by exactly one
		// worker via fetch_add, so there's no contention on the bytes we touch here.
		//
		// Cross-process visibility: the coordinator calls WaitForProc() on every worker
		// before reading FailureRecords. Process join acts as a full memory barrier on
		// both sides, guaranteeing these writes are visible to the coordinator's Memcpy
		// in GetFailureRecords. Do NOT read FailureRecords without a prior WaitForProc.
		Header->FailureRecords[Slot].PSOIndex = PSOIndex;
		Header->FailureRecords[Slot].HResult  = HResult;
	}
	// else: capacity exhausted; drop the record. FailedCount still tracks the real total.
}

uint32 FSODBSharedView::GetFailureRecords(TArray<FSODBSharedFailureRecord>& OutRecords) const
{
	OutRecords.Reset();
	if (!Header)
	{
		return 0;
	}
	std::atomic_ref<uint32> SlotsClaimed(Header->FailureSlotsClaimed);
	const uint32 Claimed   = SlotsClaimed.load(std::memory_order_relaxed);
	const uint32 NumStored = FMath::Min(Claimed, (uint32)SODB_MAX_FAILURE_RECORDS);
	OutRecords.SetNumUninitialized((int32)NumStored);
	if (NumStored > 0)
	{
		FMemory::Memcpy(OutRecords.GetData(), Header->FailureRecords,
			(SIZE_T)NumStored * sizeof(FSODBSharedFailureRecord));
	}
	return NumStored;
}

bool FSODBSharedView::BuildStreamForCompile(
	int32 Index,
	TArray<uint8>& OutScratch,
	TArray<D3D12_INPUT_ELEMENT_DESC>& OutInputElements,
	const uint8*& OutKeyData,
	uint32& OutKeySize,
	uint32& OutVersion) const
{
	if (!Header || Index < 0 || (uint32)Index >= Header->NumEntries)
	{
		return false;
	}

	const FSODBSharedDesc& Desc = Descs[Index];

	OutVersion = Desc.Version;
	OutKeyData = (Desc.KeySize > 0) ? (Base + Desc.KeyOffset) : nullptr;
	OutKeySize = Desc.KeySize;

	OutScratch.Reset();
	OutInputElements.Reset();

	// ---- Compute path ----
	// Stream layout: [SerializedRootSig][CS]
	if (!Desc.bIsGraphics)
	{
		const uint32 CSSize   = Desc.StageDXBCSize[SF_Compute];
		const uint32 CSOffset = Desc.StageDXBCOffset[SF_Compute];
		if (CSSize == 0 || CSOffset == 0)
		{
			return false;
		}

		if (Desc.RootSigSize > 0)
		{
			CD3DX12_PIPELINE_STATE_STREAM_SERIALIZED_ROOT_SIGNATURE Sub;
			Sub = CD3DX12_SERIALIZED_ROOT_SIGNATURE_DESC(Base + Desc.RootSigOffset, (SIZE_T)Desc.RootSigSize);
			AppendSubobject(OutScratch, Sub);
		}

		CD3DX12_PIPELINE_STATE_STREAM_CS CSSub;
		CSSub = D3D12_SHADER_BYTECODE{ Base + CSOffset, (SIZE_T)CSSize };
		AppendSubobject(OutScratch, CSSub);

		return true;
	}

	// Graphics: rebuild the stream from raw materials. INPUT_LAYOUT is appended last from
	// a worker-local D3D12_INPUT_ELEMENT_DESC array (SemanticName must be a pointer into
	// the worker's own address space).
	if (Desc.GraphicsStateSize != sizeof(FD3D12GraphicsPSOState))
	{
		return false;
	}
	const FD3D12GraphicsPSOState* StatePtr = reinterpret_cast<const FD3D12GraphicsPSOState*>(Base + Desc.GraphicsStateOffset);

	TArrayView<const uint8> StageViews[SF_NumGraphicsFrequencies];
	for (int32 Stage = 0; Stage < SF_NumGraphicsFrequencies; ++Stage)
	{
		const uint32 Sz  = Desc.StageDXBCSize[Stage];
		const uint32 Off = Desc.StageDXBCOffset[Stage];
		if (Sz > 0 && Off > 0)
		{
			StageViews[Stage] = TArrayView<const uint8>(Base + Off, (int32)Sz);
		}
	}

	if (!BuildGraphicsPipelineStateStream(*StatePtr,
			Desc.RootSigSize > 0 ? Base + Desc.RootSigOffset : nullptr,
			(SIZE_T)Desc.RootSigSize,
			StageViews,
			OutScratch))
	{
		return false;
	}

	// OutInputElements must outlive the CompilePipelineState call -- the appended
	// INPUT_LAYOUT subobject's pInputElementDescs points into it.
	if (Desc.NumInputElements > 0)
	{
		const FSODBSharedInputElement* SrcElems =
			reinterpret_cast<const FSODBSharedInputElement*>(Base + Desc.InputElementOffset);

		OutInputElements.SetNum((int32)Desc.NumInputElements);
		for (uint32 ElemIndex = 0; ElemIndex < Desc.NumInputElements; ++ElemIndex)
		{
			OutInputElements[ElemIndex].SemanticName         = kAssumedInputSemanticName;
			OutInputElements[ElemIndex].SemanticIndex        = SrcElems[ElemIndex].SemanticIndex;
			OutInputElements[ElemIndex].Format               = (DXGI_FORMAT)SrcElems[ElemIndex].Format;
			OutInputElements[ElemIndex].InputSlot            = SrcElems[ElemIndex].InputSlot;
			OutInputElements[ElemIndex].AlignedByteOffset    = SrcElems[ElemIndex].AlignedByteOffset;
			OutInputElements[ElemIndex].InputSlotClass       = (D3D12_INPUT_CLASSIFICATION)SrcElems[ElemIndex].InputSlotClass;
			OutInputElements[ElemIndex].InstanceDataStepRate = SrcElems[ElemIndex].InstanceDataStepRate;
		}

		CD3DX12_PIPELINE_STATE_STREAM_INPUT_LAYOUT Sub;
		Sub = D3D12_INPUT_LAYOUT_DESC{ OutInputElements.GetData(), (UINT)OutInputElements.Num() };
		AppendSubobject(OutScratch, Sub);
	}

	return true;
}

} // namespace ASDTool
