// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

static constexpr uint64 SODB_MAX_BLOB_SIZE = (uint64)MAX_int32;

static bool TryAlignUp64(uint64 Value, uint64 Alignment, uint64& OutValue)
{
	const uint64 Mask = Alignment - 1;
	if (Value > TNumericLimits<uint64>::Max() - Mask)
	{
		return false;
	}
	OutValue = (Value + Mask) & ~Mask;
	return true;
}

static bool TryAppendAligned(uint64& Cursor, uint64 Size)
{
	if (Size == 0)
	{
		return true;
	}

	uint64 Aligned = 0;
	if (Size > SODB_MAX_BLOB_SIZE || !TryAlignUp64(Cursor, SODB_BLOB_ALIGNMENT, Aligned)
		|| Size > TNumericLimits<uint64>::Max() - Aligned)
	{
		return false;
	}
	Cursor = Aligned + Size;
	return true;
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

	const uint64 HeaderBytes = sizeof(FSODBSharedHeader);
	const uint64 DescTableBytes = sizeof(FSODBSharedDesc) * static_cast<uint64>(Indices.Num());
	if (DescTableBytes > TNumericLimits<uint64>::Max() - HeaderBytes)
	{
		return TNumericLimits<uint64>::Max();
	}

	uint64 BlobBytes = 0;
	bool bOverflow = false;
	auto AddAligned = [&BlobBytes, &bOverflow](uint64 Size)
	{
		if (!bOverflow && !TryAppendAligned(BlobBytes, Size))
		{
			bOverflow = true;
		}
	};

	for (int32 Idx : Indices)
	{
		const FSODBEntry& Entry = Entries[Idx];
		AddAligned(static_cast<uint64>(Entry.Key.Num()));
		AddAligned(static_cast<uint64>(Entry.RootSigData.Num()));

		for (int32 Stage = 0; Stage < SF_NumStandardFrequencies; ++Stage)
		{
			AddAligned(static_cast<uint64>(Entry.StageDXBC[Stage].Num()));
		}

		if (Entry.EntryType == ESODBEntryType::Graphics)
		{
			AddAligned(static_cast<uint64>(Entry.InputElements.Num()) * sizeof(FSODBSharedInputElement));
			AddAligned(sizeof(FD3D12GraphicsPSOState));
		}
		else if (Entry.EntryType == ESODBEntryType::Partial)
		{
			AddAligned(static_cast<uint64>(Entry.PartialProgramName.Len()) * sizeof(TCHAR));
			AddAligned(static_cast<uint64>(Entry.PartialExportName.Len()) * sizeof(TCHAR));
		}
	}

	uint64 BlobBase = 0;
	if (bOverflow || !TryAlignUp64(HeaderBytes + DescTableBytes, SODB_BLOB_ALIGNMENT, BlobBase)
		|| BlobBytes > TNumericLimits<uint64>::Max() - BlobBase)
	{
		return TNumericLimits<uint64>::Max();
	}
	return BlobBase + BlobBytes;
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
	if (SubsetSize == TNumericLimits<uint64>::Max())
	{
		UE_LOGF(LogASDTool, Error,
			"FSODBSharedRegionWriter::SerializeSubset: region size overflow or a blob exceeds %llu bytes.",
			(unsigned long long)SODB_MAX_BLOB_SIZE);
		return false;
	}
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
	Header->Magic = SODB_SHARED_MAGIC;
	Header->FormatVersion = SODB_SHARED_VERSION;
	Header->NumEntries = static_cast<uint32>(Indices.Num());
	Header->TotalSize = DestSize;
	Header->DescTableOffset = sizeof(FSODBSharedHeader);
	if (!TryAlignUp64(
		Header->DescTableOffset + sizeof(FSODBSharedDesc) * static_cast<uint64>(Indices.Num()),
		SODB_BLOB_ALIGNMENT, Header->BlobBaseOffset)
		|| Header->BlobBaseOffset > DestSize)
	{
		UE_LOGF(LogASDTool, Error, "FSODBSharedRegionWriter::SerializeSubset: descriptor table size overflow.");
		return false;
	}

	FSODBSharedDesc* Descs = reinterpret_cast<FSODBSharedDesc*>(Base + Header->DescTableOffset);
	uint64 BlobCursor = Header->BlobBaseOffset;
	bool bSerializeFailed = false;

	// ReserveBlob returns a 64-bit offset, or zero after logging an invalid size or overflow.
	auto ReserveBlob = [&](uint64 BlobSize) -> uint64
	{
		if (BlobSize == 0)
		{
			return 0;
		}

		uint64 Aligned = 0;
		if (BlobSize > SODB_MAX_BLOB_SIZE
			|| !TryAlignUp64(BlobCursor, SODB_BLOB_ALIGNMENT, Aligned)
			|| Aligned > DestSize || BlobSize > DestSize - Aligned)
		{
			UE_LOGF(LogASDTool, Error,
				"FSODBSharedRegionWriter::SerializeSubset: blob does not fit at offset %llu (size %llu).",
				(unsigned long long)BlobCursor, (unsigned long long)BlobSize);
			bSerializeFailed = true;
			return 0;
		}

		BlobCursor = Aligned + BlobSize;
		return Aligned;
	};

	auto AppendBlob = [&](const void* Src, uint64 BlobSize) -> uint64
	{
		if (BlobSize == 0)
		{
			return 0;
		}
		if (!Src)
		{
			UE_LOGF(LogASDTool, Error, "FSODBSharedRegionWriter::SerializeSubset: non-empty blob has no data.");
			bSerializeFailed = true;
			return 0;
		}

		const uint64 Offset = ReserveBlob(BlobSize);
		if (!bSerializeFailed)
		{
			FMemory::Memcpy(Base + Offset, Src, static_cast<SIZE_T>(BlobSize));
		}
		return Offset;
	};

	for (int32 Index = 0; Index < Indices.Num() && !bSerializeFailed; ++Index)
	{
		const int32 Idx = Indices[Index];
		const FSODBEntry& Entry = Entries[Idx];
		FSODBSharedDesc& Desc = Descs[Index];

		Desc.Version = Entry.Version;
		Desc.EntryType = static_cast<uint8>(Entry.EntryType);
		Desc.KeySize = static_cast<uint32>(Entry.Key.Num());
		Desc.KeyOffset = AppendBlob(Entry.Key.GetData(), Entry.Key.Num());
		// Entries here come from an SODB read, which fills RootSigData; RootSigBlob is only set during generation.
		Desc.RootSigSize = static_cast<uint32>(Entry.RootSigData.Num());
		Desc.RootSigOffset = AppendBlob(Entry.RootSigData.GetData(), Entry.RootSigData.Num());

		for (int32 Stage = 0; Stage < SF_NumStandardFrequencies && !bSerializeFailed; ++Stage)
		{
			const TArray<uint8>& DXBC = Entry.StageDXBC[Stage];
			Desc.StageDXBCSize[Stage] = static_cast<uint32>(DXBC.Num());
			Desc.StageDXBCOffset[Stage] = AppendBlob(DXBC.GetData(), DXBC.Num());
		}

		if (Entry.EntryType == ESODBEntryType::Partial && !bSerializeFailed)
		{
			// Len() <= MAX_int32, so the byte count fits uint32; ReserveBlob rejects anything over MAX_int32.
			Desc.PartialProgramType = static_cast<uint8>(Entry.PartialProgramType);
			Desc.PartialProgramVariant = static_cast<uint8>(Entry.PartialProgramVariant);
			Desc.PartialProgramNameSize = static_cast<uint32>(static_cast<uint64>(Entry.PartialProgramName.Len()) * sizeof(TCHAR));
			Desc.PartialProgramNameOffset = AppendBlob(*Entry.PartialProgramName, Desc.PartialProgramNameSize);
			Desc.PartialExportNameSize = static_cast<uint32>(static_cast<uint64>(Entry.PartialExportName.Len()) * sizeof(TCHAR));
			Desc.PartialExportNameOffset = AppendBlob(*Entry.PartialExportName, Desc.PartialExportNameSize);
		}
		else if (Entry.EntryType == ESODBEntryType::Graphics && !bSerializeFailed)
		{
			const int32 NumElems = Entry.InputElements.Num();
			Desc.NumInputElements = static_cast<uint32>(NumElems);
			if (NumElems > 0)
			{
				const uint64 ElemBytes = static_cast<uint64>(NumElems) * sizeof(FSODBSharedInputElement);
				Desc.InputElementOffset = ReserveBlob(ElemBytes);
				if (!bSerializeFailed)
				{
					FSODBSharedInputElement* Out = reinterpret_cast<FSODBSharedInputElement*>(Base + Desc.InputElementOffset);
					for (int32 ElemIndex = 0; ElemIndex < NumElems; ++ElemIndex)
					{
						const D3D12_INPUT_ELEMENT_DESC& In = Entry.InputElements[ElemIndex];
						Out[ElemIndex].SemanticIndex = In.SemanticIndex;
						Out[ElemIndex].Format = static_cast<uint32>(In.Format);
						Out[ElemIndex].InputSlot = In.InputSlot;
						Out[ElemIndex].AlignedByteOffset = In.AlignedByteOffset;
						Out[ElemIndex].InputSlotClass = static_cast<uint32>(In.InputSlotClass);
						Out[ElemIndex].InstanceDataStepRate = In.InstanceDataStepRate;
					}
				}
			}

			Desc.GraphicsStateSize = static_cast<uint32>(sizeof(FD3D12GraphicsPSOState));
			Desc.GraphicsStateOffset = AppendBlob(&Entry.GraphicsState, sizeof(FD3D12GraphicsPSOState));
		}
	}

	if (bSerializeFailed)
	{
		return false;
	}
	check(BlobCursor <= DestSize);
	return true;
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
	if (HeaderCandidate->TotalSize < sizeof(FSODBSharedHeader) || HeaderCandidate->TotalSize > MappedSize)
	{
		UE_LOGF(LogASDTool, Error, "FSODBSharedView::Open: invalid TotalSize %llu for mapped size %llu.",
			(unsigned long long)HeaderCandidate->TotalSize, (unsigned long long)MappedSize);
		return false;
	}

	if (HeaderCandidate->NumEntries > MAX_int32
		|| HeaderCandidate->DescTableOffset < sizeof(FSODBSharedHeader)
		|| HeaderCandidate->DescTableOffset % alignof(FSODBSharedDesc) != 0
		|| HeaderCandidate->DescTableOffset > HeaderCandidate->TotalSize)
	{
		UE_LOGF(LogASDTool, Error, "FSODBSharedView::Open: invalid descriptor table offset or count.");
		return false;
	}

	const uint64 DescTableBytes = static_cast<uint64>(HeaderCandidate->NumEntries) * sizeof(FSODBSharedDesc);
	if (DescTableBytes > HeaderCandidate->TotalSize - HeaderCandidate->DescTableOffset)
	{
		UE_LOGF(LogASDTool, Error, "FSODBSharedView::Open: descriptor table is outside the shared region.");
		return false;
	}

	const uint64 DescTableEnd = HeaderCandidate->DescTableOffset + DescTableBytes;
	if (HeaderCandidate->BlobBaseOffset < DescTableEnd
		|| HeaderCandidate->BlobBaseOffset > HeaderCandidate->TotalSize
		|| HeaderCandidate->BlobBaseOffset % SODB_BLOB_ALIGNMENT != 0)
	{
		UE_LOGF(LogASDTool, Error, "FSODBSharedView::Open: invalid blob region offset.");
		return false;
	}

	Base   = static_cast<uint8*>(MappedBase);
	Size   = MappedSize;
	Header = HeaderCandidate;
	Descs  = reinterpret_cast<const FSODBSharedDesc*>(Base + Header->DescTableOffset);
	return true;
}

bool FSODBSharedView::IsBlobInRegion(uint64 Offset, uint64 BlobSize) const
{
	return Header
		&& BlobSize <= SODB_MAX_BLOB_SIZE
		&& Offset >= Header->BlobBaseOffset
		&& Offset <= Header->TotalSize
		&& BlobSize <= Header->TotalSize - Offset;
}

TConstArrayView<uint8> FSODBSharedView::GetGroupKey(int32 Index) const
{
	if (!Header || Index < 0 || static_cast<uint32>(Index) >= Header->NumEntries)
	{
		return {};
	}
	const FSODBSharedDesc& Desc = Descs[Index];
	if (Desc.KeySize == 0 || !IsBlobInRegion(Desc.KeyOffset, Desc.KeySize))
	{
		return {};
	}
	return MakeArrayView(Base + Desc.KeyOffset, static_cast<int32>(Desc.KeySize));
}

ESODBEntryType FSODBSharedView::GetEntryType(int32 Index) const
{
	if (!Header || Index < 0 || static_cast<uint32>(Index) >= Header->NumEntries)
	{
		return ESODBEntryType::Compute;
	}
	return static_cast<ESODBEntryType>(Descs[Index].EntryType);
}

bool FSODBSharedView::BuildPartialEntry(int32 Index, FSODBEntry& OutEntry) const
{
	if (GetEntryType(Index) != ESODBEntryType::Partial)
	{
		return false;
	}

	const FSODBSharedDesc& Desc = Descs[Index];

	// Reject values the writer never produces.
	const ESODBPartialProgramType PartialProgramType = static_cast<ESODBPartialProgramType>(Desc.PartialProgramType);
	const EShaderPipelineUsageFlags PartialProgramVariant = static_cast<EShaderPipelineUsageFlags>(Desc.PartialProgramVariant);
	const bool bValidProgramType = PartialProgramType == ESODBPartialProgramType::Vertex
		|| PartialProgramType == ESODBPartialProgramType::Pixel
		|| PartialProgramType == ESODBPartialProgramType::Mesh;
	const EShaderFrequency Frequency = GetPartialProgramFrequency(PartialProgramType);
	if (!bValidProgramType || !IsValidPartialProgramVariant(Frequency, PartialProgramVariant))
	{
		return false;
	}

	auto CopyBlob = [this](uint64 Offset, uint32 BlobSize, TArray<uint8>& OutBytes) -> bool
	{
		OutBytes.Reset();
		if (BlobSize == 0)
		{
			return true;
		}
		if (!IsBlobInRegion(Offset, BlobSize))
		{
			return false;
		}
		OutBytes.Append(Base + Offset, static_cast<int32>(BlobSize));
		return true;
	};

	auto CopyName = [this](uint64 Offset, uint32 BlobSize, FString& OutName) -> bool
	{
		OutName.Reset();
		if (BlobSize == 0)
		{
			return true;
		}
		if (BlobSize % sizeof(TCHAR) != 0 || !IsBlobInRegion(Offset, BlobSize))
		{
			return false;
		}
		OutName = FString::ConstructFromPtrSize(reinterpret_cast<const TCHAR*>(Base + Offset), static_cast<int32>(BlobSize / sizeof(TCHAR)));
		return true;
	};

	OutEntry.EntryType = ESODBEntryType::Partial;
	OutEntry.PartialProgramType = PartialProgramType;
	OutEntry.PartialProgramVariant = PartialProgramVariant;
	OutEntry.Version = Desc.Version;
	OutEntry.RootSigBlob = nullptr;
	OutEntry.StreamData.Reset();
	OutEntry.InputElements.Reset();

	bool bValid = CopyBlob(Desc.KeyOffset, Desc.KeySize, OutEntry.Key)
		&& CopyBlob(Desc.RootSigOffset, Desc.RootSigSize, OutEntry.RootSigData)
		&& CopyName(Desc.PartialProgramNameOffset, Desc.PartialProgramNameSize, OutEntry.PartialProgramName)
		&& CopyName(Desc.PartialExportNameOffset, Desc.PartialExportNameSize, OutEntry.PartialExportName);
	for (int32 Stage = 0; Stage < SF_NumStandardFrequencies; ++Stage)
	{
		bValid = bValid && CopyBlob(Desc.StageDXBCOffset[Stage], Desc.StageDXBCSize[Stage], OutEntry.StageDXBC[Stage]);
	}
	return bValid;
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
	if (!Header || Index < 0 || static_cast<uint32>(Index) >= Header->NumEntries)
	{
		return false;
	}

	const FSODBSharedDesc& Desc = Descs[Index];
	if (Desc.KeySize > 0 && !IsBlobInRegion(Desc.KeyOffset, Desc.KeySize))
	{
		return false;
	}

	OutVersion = Desc.Version;
	OutKeyData = Desc.KeySize > 0 ? Base + Desc.KeyOffset : nullptr;
	OutKeySize = Desc.KeySize;

	OutScratch.Reset();
	OutInputElements.Reset();

	// Partial programs are state objects, not pipeline state streams; see BuildPartialEntry.
	if (Desc.EntryType == static_cast<uint8>(ESODBEntryType::Partial))
	{
		return false;
	}

	// ---- Compute path ----
	// Stream layout: [SerializedRootSig][CS]
	if (Desc.EntryType == static_cast<uint8>(ESODBEntryType::Compute))
	{
		const uint32 CSSize = Desc.StageDXBCSize[SF_Compute];
		const uint64 CSOffset = Desc.StageDXBCOffset[SF_Compute];
		if (CSSize == 0 || !IsBlobInRegion(CSOffset, CSSize))
		{
			return false;
		}

		if (Desc.RootSigSize > 0)
		{
			if (!IsBlobInRegion(Desc.RootSigOffset, Desc.RootSigSize))
			{
				return false;
			}
			CD3DX12_PIPELINE_STATE_STREAM_SERIALIZED_ROOT_SIGNATURE Sub;
			Sub = CD3DX12_SERIALIZED_ROOT_SIGNATURE_DESC(Base + Desc.RootSigOffset, static_cast<SIZE_T>(Desc.RootSigSize));
			AppendSubobject(OutScratch, Sub);
		}

		CD3DX12_PIPELINE_STATE_STREAM_CS CSSub;
		CSSub = D3D12_SHADER_BYTECODE{ Base + CSOffset, static_cast<SIZE_T>(CSSize) };
		AppendSubobject(OutScratch, CSSub);

		return true;
	}

	// Graphics: rebuild the stream from raw materials. INPUT_LAYOUT is appended last from
	// a worker-local D3D12_INPUT_ELEMENT_DESC array (SemanticName must be a pointer into
	// the worker's own address space).
	if (Desc.GraphicsStateSize != sizeof(FD3D12GraphicsPSOState)
		|| !IsBlobInRegion(Desc.GraphicsStateOffset, Desc.GraphicsStateSize))
	{
		return false;
	}
	if (Desc.RootSigSize > 0 && !IsBlobInRegion(Desc.RootSigOffset, Desc.RootSigSize))
	{
		return false;
	}
	const FD3D12GraphicsPSOState* StatePtr = reinterpret_cast<const FD3D12GraphicsPSOState*>(Base + Desc.GraphicsStateOffset);

	TArrayView<const uint8> StageViews[SF_NumGraphicsFrequencies];
	for (int32 Stage = 0; Stage < SF_NumGraphicsFrequencies; ++Stage)
	{
		const uint32 StageSize = Desc.StageDXBCSize[Stage];
		const uint64 StageOffset = Desc.StageDXBCOffset[Stage];
		if (StageSize > 0)
		{
			if (!IsBlobInRegion(StageOffset, StageSize))
			{
				return false;
			}
			StageViews[Stage] = TArrayView<const uint8>(Base + StageOffset, static_cast<int32>(StageSize));
		}
	}

	if (!BuildGraphicsPipelineStateStream(*StatePtr,
			Desc.RootSigSize > 0 ? Base + Desc.RootSigOffset : nullptr,
			static_cast<SIZE_T>(Desc.RootSigSize),
			StageViews,
			OutScratch))
	{
		return false;
	}

	// OutInputElements must outlive the CompilePipelineState call -- the appended
	// INPUT_LAYOUT subobject's pInputElementDescs points into it.
	if (Desc.NumInputElements > 0)
	{
		if (Desc.NumInputElements > MAX_int32)
		{
			return false;
		}
		const uint64 InputElementBytes = static_cast<uint64>(Desc.NumInputElements) * sizeof(FSODBSharedInputElement);
		if (!IsBlobInRegion(Desc.InputElementOffset, InputElementBytes))
		{
			return false;
		}

		const FSODBSharedInputElement* SrcElems =
			reinterpret_cast<const FSODBSharedInputElement*>(Base + Desc.InputElementOffset);
		OutInputElements.SetNum(static_cast<int32>(Desc.NumInputElements));
		for (uint32 ElemIndex = 0; ElemIndex < Desc.NumInputElements; ++ElemIndex)
		{
			OutInputElements[ElemIndex].SemanticName = kAssumedInputSemanticName;
			OutInputElements[ElemIndex].SemanticIndex = SrcElems[ElemIndex].SemanticIndex;
			OutInputElements[ElemIndex].Format = static_cast<DXGI_FORMAT>(SrcElems[ElemIndex].Format);
			OutInputElements[ElemIndex].InputSlot = SrcElems[ElemIndex].InputSlot;
			OutInputElements[ElemIndex].AlignedByteOffset = SrcElems[ElemIndex].AlignedByteOffset;
			OutInputElements[ElemIndex].InputSlotClass = static_cast<D3D12_INPUT_CLASSIFICATION>(SrcElems[ElemIndex].InputSlotClass);
			OutInputElements[ElemIndex].InstanceDataStepRate = SrcElems[ElemIndex].InstanceDataStepRate;
		}

		CD3DX12_PIPELINE_STATE_STREAM_INPUT_LAYOUT Sub;
		Sub = D3D12_INPUT_LAYOUT_DESC{ OutInputElements.GetData(), static_cast<UINT>(OutInputElements.Num()) };
		AppendSubobject(OutScratch, Sub);
	}

	return true;
}

} // namespace ASDTool
