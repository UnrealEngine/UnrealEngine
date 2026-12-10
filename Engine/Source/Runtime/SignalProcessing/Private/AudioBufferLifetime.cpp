// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DSP/AudioBufferLifetime.h"

#include "Containers/AllowShrinking.h"
#include "Containers/Array.h"
#include "DSP/AlignedBuffer.h"
#include "DSP/FloatArrayMath.h"
#include "HAL/IConsoleManager.h"
#include "HAL/UnrealMemory.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AssertionMacros.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "AudioBufferRowPool.h"
#include "SignalProcessingModule.h"
#include "Templates/TypeCompatibleBytes.h"
#include "Templates/UnrealTemplate.h"

#include <atomic>

namespace Audio::AudioBufferMemory
{
	// Diagnostics only, so shipping doesn't pay for them. A line each, since tables on several threads update them per row.
#define UE_AUDIO_BUFFER_COUNTERS !UE_BUILD_SHIPPING
#if UE_AUDIO_BUFFER_COUNTERS
	alignas(PLATFORM_CACHE_LINE_SIZE) static std::atomic<int64> GResidentBytes { 0 };
	// The most resident at once since the last read, which is what a pool has to hold: rows taken and freed within a block
	// never show in GResidentBytes read between blocks. Tables publish once a block, so this is a floor when tables run in
	// parallel, and GPeakBoundBytes, which adds each table's highest rise in the window as if they all peaked together, is a
	// ceiling. Each read starts a new window.
	alignas(PLATFORM_CACHE_LINE_SIZE) static std::atomic<int64> GPeakResidentBytes { 0 };
	alignas(PLATFORM_CACHE_LINE_SIZE) static std::atomic<int64> GPeakBoundBytes { 0 };
	static std::atomic<uint32> GPeakWindow { 0 };
	alignas(PLATFORM_CACHE_LINE_SIZE) static std::atomic<uint64> GNumAllocations { 0 };
	alignas(PLATFORM_CACHE_LINE_SIZE) static std::atomic<int64> GWarmBytes { 0 };
#endif

	// Off by default because a busy graph makes one scope per row per block, which would flood a cpu capture.
	static bool bTraceAllocationsCVar = false;
	static FAutoConsoleVariableRef CVarTraceAllocations(
		TEXT("au.AudioBuffer.TraceAllocations"),
		bTraceAllocationsCVar,
		TEXT("Emit an Insights cpu scope for every audio buffer row allocation and free."),
		ECVF_Default);

	// Read per allocation. Each row records where it came from, so flipping this mid-run is safe.
	static bool bUseRowPoolCVar = true;
	static FAutoConsoleVariableRef CVarUseRowPool(
		TEXT("au.AudioBuffer.UseRowPool"),
		bUseRowPoolCVar,
		TEXT("Audio buffer rows come from a shared lock-free pool of pages instead of a malloc and free each. ")
		TEXT("A node that keeps a sample pointer past its row's lifetime then reads another graph's audio, or faults ")
		TEXT("on a page a trim gave back, rather than reading freed heap memory; validate with au.AudioBuffer.PoisonRecycledRows."),
		ECVF_Default);

	void* Malloc(const SIZE_T InNumBytes)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE_STR_CONDITIONAL("AudioBufferMemory::Malloc", bTraceAllocationsCVar);

		using AudioBufferRowPool::ERowSource;
		return AudioBufferRowPool::Allocate(InNumBytes, bUseRowPoolCVar ? ERowSource::Pool : ERowSource::Heap);
	}

	void Free(void* InPtr)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE_STR_CONDITIONAL("AudioBufferMemory::Free", bTraceAllocationsCVar);

		AudioBufferRowPool::Free(InPtr);
	}

	FRowSource GetRowSource(const SIZE_T InNumBytes)
	{
		return { bUseRowPoolCVar ? AudioBufferRowPool::FindSource(InNumBytes) : INDEX_NONE };
	}

	void* Malloc(const FRowSource InSource, const SIZE_T InNumBytes)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE_STR_CONDITIONAL("AudioBufferMemory::Malloc", bTraceAllocationsCVar);

		return AudioBufferRowPool::AllocateFromSource(InSource.Index, InNumBytes);
	}

	int64 GetPoolPageBytes()
	{
		return AudioBufferRowPool::GetPageBytesHeld();
	}

	int64 ReclaimPool()
	{
		return AudioBufferRowPool::Reclaim();
	}

	void ReclaimPoolIfDue()
	{
		AudioBufferRowPool::ReclaimIfDue();
	}

	uint64 ConsumePoolSharedOps()
	{
		return AudioBufferRowPool::ConsumeSharedOps();
	}

	uint64 ConsumePoolHeapFallbacks()
	{
		return AudioBufferRowPool::ConsumeHeapFallbacks();
	}

	uint64 ConsumePoolLockWaits()
	{
		return AudioBufferRowPool::ConsumeLockWaits();
	}

#if !UE_BUILD_SHIPPING
	void HoldPoolListAsReclaimForTest(const SIZE_T InNumBytes, const bool bInHold)
	{
		AudioBufferRowPool::HoldAsReclaimForTest(InNumBytes, bInHold);
	}

	uint64 GetPoolReclaimLaunchesForTest()
	{
		return AudioBufferRowPool::GetReclaimLaunchesForTest();
	}
#endif

	int64 GetPoolBytesOut()
	{
		return AudioBufferRowPool::GetBytesOut();
	}

	int64 GetResidentBytes()
	{
#if UE_AUDIO_BUFFER_COUNTERS
		return GResidentBytes.load(std::memory_order_relaxed);
#else
		return 0;
#endif
	}

	int64 GetWarmBytes()
	{
#if UE_AUDIO_BUFFER_COUNTERS
		return GWarmBytes.load(std::memory_order_relaxed);
#else
		return 0;
#endif
	}

	int64 ConsumePeakResidentBytes()
	{
#if UE_AUDIO_BUFFER_COUNTERS
		return GPeakResidentBytes.exchange(GResidentBytes.load(std::memory_order_relaxed), std::memory_order_relaxed);
#else
		return 0;
#endif
	}

	int64 ConsumePeakResidentBound()
	{
#if UE_AUDIO_BUFFER_COUNTERS
		// The window moves first, so a table publishing now either lands in the bytes read here or starts its rise from
		// before its publish, which counts it twice at worst; a ceiling can take that.
		GPeakWindow.fetch_add(1);
		return GPeakBoundBytes.exchange(GResidentBytes.load());
#else
		return 0;
#endif
	}

	uint64 GetNumAllocations()
	{
#if UE_AUDIO_BUFFER_COUNTERS
		return GNumAllocations.load(std::memory_order_relaxed);
#else
		return 0;
#endif
	}

	// Counted by the table rather than the hooks, because Free isn't told the size and the table always knows it.
	// InPeakDelta is the table's highest point since its last publish, relative to what it last published. Added to the
	// total before this publish, it's what was resident at that moment, as long as other tables published around it.
	static void PublishRowCounts(const int64 InResidentBytesDelta, const int64 InNumAllocations, const int64 InPeakDelta)
	{
#if UE_AUDIO_BUFFER_COUNTERS
		int64 Before = 0;
		if (InResidentBytesDelta != 0)
		{
			Before = GResidentBytes.fetch_add(InResidentBytesDelta);
		}
		else
		{
			Before = GResidentBytes.load(std::memory_order_relaxed);
		}
		if (InNumAllocations != 0)
		{
			GNumAllocations.fetch_add(static_cast<uint64>(InNumAllocations), std::memory_order_relaxed);
		}
		const int64 Resident = Before + FMath::Max(InPeakDelta, InResidentBytesDelta);
		int64 Peak = GPeakResidentBytes.load(std::memory_order_relaxed);
		while (Resident > Peak && !GPeakResidentBytes.compare_exchange_weak(Peak, Resident, std::memory_order_relaxed))
		{
		}
#endif
	}
}

#if !UE_BUILD_SHIPPING
namespace Audio::AudioBufferLifetimePrivate
{
	// A node that keeps a sample pointer across blocks reads plausible audio from a recycled row, which no audio diff
	// catches. Poisoned and kept a block longer, the same read gives NaN.
	static bool bPoisonRecycledRows = false;
	static FAutoConsoleVariableRef CVarPoisonRecycledRows(
		TEXT("au.AudioBuffer.PoisonRecycledRows"),
		bPoisonRecycledRows,
		TEXT("Dev only. Fill each recycled audio buffer row with NaN and free it after the next sweep instead of at once, so a stale ")
		TEXT("sample pointer reads NaN rather than recycled audio. Rows asked for uninitialized start as NaN too. Costs up to two ")
		TEXT("blocks' worth of extra row memory per table."),
		ECVF_Default);

	// A quiet NaN, with a payload that is easy to spot in a debugger.
	static constexpr uint32 PoisonBits = 0x7FC0DEAD;
}
#endif // !UE_BUILD_SHIPPING

namespace Audio::AudioBufferLifetimePrivate
{
	// A busy graph allocates the same rows every block, so freeing them to the pool at the boundary and allocating them
	// again is pure churn: the pool keeps the pages committed either way.
	static int32 WarmRowsCVar = 1;
	static FAutoConsoleVariableRef CVarWarmRows(
		TEXT("au.AudioBuffer.WarmRows"),
		WarmRowsCVar,
		TEXT("At a block boundary, keep the samples of the rows recycled there for the block's own allocations instead of freeing them, ")
		TEXT("and free whatever is left at the next boundary. 0 frees every row at the boundary, as before. Read at each boundary.\n")
		TEXT("Default: 1"),
		ECVF_Default);
}

namespace Audio
{
	/**
	 * Never reused, so a handle from a previous lease cannot match a later one by accident. Starts at 1
	 * because zero is what an unbound handle and an unleased table both hold.
	 */
	static std::atomic<uint64> GNextTableId { 1 };

	FAudioBufferTable::FAudioBufferTable(const int32 InNumRows, const int32 InNumFrames, const FName InOwner)
	{
		Reinitialize(InNumRows, InNumFrames, InOwner);
	}

	FAudioBufferTable::~FAudioBufferTable()
	{
		LogResidency();

		// Rows still resident free their samples with the row array, without passing through RecycleRow.
		UnpublishedResidentBytes -= static_cast<int64>(ResidentRows.Num()) * static_cast<int64>(GetRowBytes());
		WarmSamples.Reset();
		PublishCounters();
	}

	void FAudioBufferTable::Reinitialize(const int32 InNumRows, const int32 InNumFrames, const FName InOwner)
	{
		check(InNumRows >= 0);
		check(InNumFrames > 0);
		check(ResidentRows.IsEmpty());
		// Kept blocks are the old row size, which the new lease may not share.
		ReleaseWarmSamples();
		PublishCounters();

		NumFrames = InNumFrames;
		Owner = InOwner;
		InitialNumRows = InNumRows;

		PeakResidentRows = 0;
		NumClones = 0;
		NumRowsMaterialized = 0;
		NumRowsReused = 0;
		NumBlocks = 0;

		ReleasePoisonedSamples();

		// Rows are rebuilt rather than carried over, so generations restart at 1 - which means a handle from
		// the last lease can name a live row at the same index and generation. Nothing is done about that
		// here: FindLiveRow rejects it on the table id before it ever indexes Rows.
		Rows.Reset();
		Rows.AddDefaulted(InNumRows);
		RetainedRows.Init(false, InNumRows);

		FreeRows.Reset();
		FreeRows.Reserve(InNumRows);
		ResidentRows.Reserve(InNumRows);
		for (int32 Index = InNumRows - 1; Index >= 0; --Index)
		{
			FreeRows.Add(Index);
		}

		// Released so a reader that sees this id also sees the rows and frame count rebuilt above.
		TableId.store(GNextTableId.fetch_add(1, std::memory_order_relaxed), std::memory_order_release);
	}

	void FAudioBufferTable::LogResidency() const
	{
		// Declared against peak resident is the measurement that says whether sparsity is buying anything on
		// a real graph. It lives here rather than in the host because a lease ends exactly once, whereas a
		// host may never reach the teardown path it would otherwise report from - MetaSound's operator
		// caching does not run under automation, which is where this needs to be readable. Rows free their
		// own samples, so the resident count is a report rather than a leak.
		// NumFrames is in here so the allocation traffic is derivable from the line rather than guessed at:
		// materialized * NumFrames * sizeof(float) is the bytes that went through AudioBufferMemory.
		UE_LOGF(LogSignalProcessing, Verbose,
			"Audio buffer table %llu '%ls': %d frames/row, %d row(s) declared (+%d grown), %d peak resident, "
			"%d materialized over %d block(s), %d clone(s), %d resident at end of life.",
			static_cast<unsigned long long>(GetTableId()), *Owner.ToString(), NumFrames, InitialNumRows,
			GetNumRowsGrown(), PeakResidentRows, NumRowsMaterialized, NumBlocks, NumClones,
			ResidentRows.Num());
	}

	FAudioBufferHandle FAudioBufferTable::CreateHandle(const int32 InPredictedConsumers, const FName InOwnerId) const
	{
		check(InPredictedConsumers >= 0);

		FAudioBufferHandle Handle;
		Handle.TableId = GetTableId();
		Handle.PredictedConsumers = InPredictedConsumers;
		Handle.OwnerId = InOwnerId;
		return Handle;
	}

	TArrayView<float> FAudioBufferTable::GetOrCreateView(FAudioBufferHandle& InOutHandle, const EAudioBufferInit InInit)
	{
		// A returned table issues only unbound handles, so it has no row to write through. Nothing routed
		// through FAudioBuffer reaches this - an unbound handle sends it to its own storage instead - so
		// this is the direct caller degrading rather than the assert below firing on a handle that is not
		// wrong so much as never issued.
		if (!ensureMsgf(IsActive(), TEXT("Writing through an audio buffer table that has been given back.")))
		{
			return TArrayView<float>();
		}

		// Branch rather than assert, because with checks compiled out this fell through to AllocateRow and
		// stamped the new RowIndex onto a handle still naming another table: the row became unreadable and
		// unreleasable, and the handle lost the row it did own. Unlike the read path this does report -
		// reaching the table's write path with a foreign handle is a mistake, not a supported state.
		if (!OwnsHandle(InOutHandle))
		{
			ensureMsgf(false,
				TEXT("Writing through a handle this table did not issue: handle names id %llu, this table is id %llu."),
				static_cast<unsigned long long>(InOutHandle.GetTableId()), static_cast<unsigned long long>(GetTableId()));

			return TArrayView<float>();
		}

		if (FAudioBufferRow* Existing = FindLiveRow(InOutHandle))
		{
			if (Existing->ShareCount > 1)
			{
				return CloneForWrite(InOutHandle);
			}

			return Existing->GetMutableSamples();
		}

		const int32 RowIndex = AllocateRow(InInit);
		FAudioBufferRow& Row = Rows[RowIndex];

		Row.ShareCount = 1;
		Row.LiveConsumers = InOutHandle.PredictedConsumers;
		Row.OwnerId = InOutHandle.OwnerId.GetDisplayIndex();

		InOutHandle.RowIndex = RowIndex;
		InOutHandle.Generation = Row.Generation;
		MarkRowIfRetained(InOutHandle);

		return Row.GetMutableSamples();
	}

	TArrayView<float> FAudioBufferTable::CloneForWrite(FAudioBufferHandle& InOutHandle)
	{
		const int32 SourceIndex = InOutHandle.RowIndex;

		// ensure, not check: the audio is right either way, just slower, and a licensee node should not crash
		// for it. Reaching here means a node wrote through a row somebody else still holds - ask CanClaim.
		ensureMsgf(false, TEXT("Audio buffer row cloned on write by '%s'. Ask CanClaim before writing in place."),
			*InOutHandle.GetOwnerId().ToString());

		// Uninitialized because every frame is about to be overwritten by the copy.
		const int32 CloneIndex = AllocateRow(EAudioBufferInit::Uninitialized);

		const TArrayView<float> Clone = Rows[CloneIndex].GetMutableSamples();
		FMemory::Memcpy(Clone.GetData(), Rows[SourceIndex].Samples.Get(), GetRowBytes());

		// The source keeps its consumer total for the reason Release gives, and loses only this reference.
		// It cannot reach zero here, because a row with a single holder would not have been cloned.
		--Rows[SourceIndex].ShareCount;
		check(Rows[SourceIndex].ShareCount >= 1);

		FAudioBufferRow& CloneRow = Rows[CloneIndex];
		CloneRow.ShareCount = 1;
		CloneRow.LiveConsumers = InOutHandle.PredictedConsumers;
		CloneRow.OwnerId = InOutHandle.OwnerId.GetDisplayIndex();

		InOutHandle.RowIndex = CloneIndex;
		InOutHandle.Generation = CloneRow.Generation;
		MarkRowIfRetained(InOutHandle);

		++NumClones;

		return Clone;
	}

	void FAudioBufferTable::ReleaseAllRowSamples()
	{
		// Taking the last one each time makes every removal from the resident list a bare pop, with no
		// back-index to repair. A silent graph costs one branch.
		while (!ResidentRows.IsEmpty())
		{
			RecycleRow(ResidentRows.Last());
		}
		ReleaseWarmSamples();

		check(FreeRows.Num() == Rows.Num());
	}

	void FAudioBufferTable::ReleaseWarmSamples()
	{
		WarmSamples.Reset();
	}

	void FAudioBufferTable::ReleaseAllRows()
	{
		ReleaseAllRowSamples();
		PublishCounters();
	}

	void FAudioBufferTable::ReleaseWarmRows()
	{
		ReleaseWarmSamples();
		PublishCounters();
	}

	void FAudioBufferTable::RecycleAllRows(const ERecycleRows InRecycle)
	{
		if (InRecycle == ERecycleRows::KeepRetained)
		{
			// The blocks this block didn't reuse go too, or an idle voice would hold them until its next boundary.
			ReleaseWarmSamples();
			RecycleUnretainedRows();
			return;
		}

#if !UE_BUILD_SHIPPING
		// Kept through one more block, so a pointer cached before the previous sweep still reads poison, not freed memory.
		// Swapped rather than moved, so neither array reallocates on the render thread each block.
		Swap(PoisonedSamplesBeforeLastSweep, PoisonedSamples);
		PoisonedSamples.Reset();
#endif // !UE_BUILD_SHIPPING

		// Last boundary's leftovers first, so no block is kept for more than one.
		ReleaseWarmSamples();
		bool bKeepWarm = AudioBufferLifetimePrivate::WarmRowsCVar != 0;
#if !UE_BUILD_SHIPPING
		// A poisoned block has to sit out the next sweep, or a stale pointer reads the next writer's audio instead of NaN.
		bKeepWarm &= !AudioBufferLifetimePrivate::bPoisonRecycledRows;
#endif // !UE_BUILD_SHIPPING
		if (bKeepWarm)
		{
			// Grows on the render thread only when a block uses more rows than any before, like ResidentRows.
			WarmSamples.Reserve(ResidentRows.Num());
			// Taken from the end, so each removal from the resident list is a bare pop.
			while (!ResidentRows.IsEmpty())
			{
				const int32 RowIndex = ResidentRows.Last();
				// Retained rows too: their host read is done by now, and the recycle strands the host's handle like any other.
				FAudioBufferSamples Kept;
				RecycleRow(RowIndex, &Kept);
				WarmSamples.Add(MoveTemp(Kept));
			}
			check(FreeRows.Num() == Rows.Num());
		}
		else
		{
			ReleaseAllRowSamples();
		}

		// Counted here rather than in the host, because this is what a block boundary *is* to the table.
		// It stays zero while nothing sweeps, which is itself the finding worth reading.
		++NumBlocks;

		PublishCounters();
	}

	void FAudioBufferTable::PublishCounters()
	{
		AudioBufferMemory::PublishRowCounts(UnpublishedResidentBytes, UnpublishedNumAllocations, UnpublishedPeakBytes);
#if UE_AUDIO_BUFFER_COUNTERS
		// A table that sweeps several times between reads counts once, at its highest. Read after the publish above, so a
		// window that moved in between starts from the bytes before it.
		const uint32 Window = AudioBufferMemory::GPeakWindow.load();
		if (Window != PeakWindow)
		{
			PeakWindow = Window;
			PeakWindowStartBytes = PublishedResidentBytes;
			PeakWindowRise = 0;
			PeakWindowCounted = 0;
		}
		const int64 Rise = PublishedResidentBytes - PeakWindowStartBytes + FMath::Max(UnpublishedPeakBytes, UnpublishedResidentBytes);
		PeakWindowRise = FMath::Max(PeakWindowRise, Rise);
		if (PeakWindowRise > PeakWindowCounted)
		{
			AudioBufferMemory::GPeakBoundBytes.fetch_add(PeakWindowRise - PeakWindowCounted, std::memory_order_relaxed);
			PeakWindowCounted = PeakWindowRise;
		}
		PublishedResidentBytes += UnpublishedResidentBytes;
		const int64 WarmBytes = static_cast<int64>(WarmSamples.Num()) * static_cast<int64>(GetRowBytes());
		if (WarmBytes != PublishedWarmBytes)
		{
			AudioBufferMemory::GWarmBytes.fetch_add(WarmBytes - PublishedWarmBytes, std::memory_order_relaxed);
			PublishedWarmBytes = WarmBytes;
		}
#endif
		UnpublishedResidentBytes = 0;
		UnpublishedPeakBytes = 0;
		UnpublishedNumAllocations = 0;
	}

	void FAudioBufferTable::SetRetained(FAudioBufferHandle& InOutHandle, const bool bInRetained)
	{
		InOutHandle.bRetained = bInRetained;
		if (bInRetained && FindLiveRow(InOutHandle) != nullptr)
		{
			MarkRowIfRetained(InOutHandle);
		}
	}

	void FAudioBufferTable::RecycleUnretainedRows()
	{
		// Walked from the end: recycling swaps the last resident row into the freed slot, and that one was already kept.
		for (int32 Slot = ResidentRows.Num() - 1; Slot >= 0; --Slot)
		{
			const int32 RowIndex = ResidentRows[Slot];
			if (!RetainedRows.IsValidIndex(RowIndex) || !RetainedRows[RowIndex])
			{
				RecycleRow(RowIndex);
			}
		}
	}

	void FAudioBufferTable::MarkRowIfRetained(const FAudioBufferHandle& InHandle)
	{
		if (!InHandle.bRetained)
		{
			return;
		}

		// Rows grow on demand, so the bits catch up here rather than in TakeFreeRow.
		if (!RetainedRows.IsValidIndex(InHandle.RowIndex))
		{
			RetainedRows.SetNum(Rows.Num(), false);
		}
		RetainedRows[InHandle.RowIndex] = true;
	}

	void FAudioBufferTable::Forward(const FAudioBufferHandle& InSource, FAudioBufferHandle& InOutDestination)
	{
		// Branch rather than assert, for the same reason GetOrCreateView does: pooling means a handle from an
		// earlier lease names a live row at a live generation, so the table id is the only thing that catches
		// it, and with checks compiled out this would forward between two graphs' rows.
		if (!OwnsHandle(InSource) || !OwnsHandle(InOutDestination))
		{
			ensureMsgf(false,
				TEXT("Forwarding between handles this table did not issue: source id %llu, destination id %llu, this table is id %llu."),
				static_cast<unsigned long long>(InSource.GetTableId()), static_cast<unsigned long long>(InOutDestination.GetTableId()),
				static_cast<unsigned long long>(GetTableId()));

			return;
		}

		checkf(&InSource != &InOutDestination, TEXT("Forwarding a handle onto itself."));

		Release(InOutDestination);

		FAudioBufferRow* Row = FindLiveRow(InSource);
		if (Row == nullptr)
		{
			return;
		}

		++Row->ShareCount;

		// The row's count is the total across every handle referring to it, so a second holder brings its
		// own readers with it.
		Row->LiveConsumers += InOutDestination.PredictedConsumers;

		InOutDestination.RowIndex = InSource.RowIndex;
		InOutDestination.Generation = InSource.Generation;
		MarkRowIfRetained(InOutDestination);
	}

	bool FAudioBufferTable::CanClaim(const FAudioBufferHandle& InHandle) const
	{
		const FAudioBufferRow* Row = FindLiveRow(InHandle);

		// An unset predicted count leaves LiveConsumers at zero, which fails this and is the right
		// answer: nothing is known about who still reads the row, so moving it would be a guess.
		return Row != nullptr && Row->ShareCount == 1 && Row->LiveConsumers == 1;
	}

	void FAudioBufferTable::Claim(FAudioBufferHandle& InOutSource, FAudioBufferHandle& InOutDestination)
	{
		checkf(&InOutSource != &InOutDestination, TEXT("Claiming a handle onto itself."));

		if (!OwnsHandle(InOutSource) || !OwnsHandle(InOutDestination))
		{
			ensureMsgf(false,
				TEXT("Claiming between handles this table did not issue: source id %llu, destination id %llu, this table is id %llu."),
				static_cast<unsigned long long>(InOutSource.GetTableId()), static_cast<unsigned long long>(InOutDestination.GetTableId()),
				static_cast<unsigned long long>(GetTableId()));

			return;
		}
		// Branch, and before the destination is released: with checks compiled out the old checkf let a
		// stale source through to a null row and a dereference, having already released the destination.
		if (!CanClaim(InOutSource))
		{
			ensureMsgf(false,
				TEXT("Claiming a row that is absent, shared, or still has consumers to run. Forward it instead."));

			return;
		}

		Release(InOutDestination);

		// CanClaim already required a live row, so this is belt and braces - but it is the dereference that
		// crashes if that ever stops being true.
		FAudioBufferRow* Row = FindLiveRow(InOutSource);
		if (Row == nullptr)
		{
			return;
		}

		// A move, not a share: the share count stays at one, which is the whole point - it leaves the
		// destination free to write through the memory rather than clone it. The row changes hands with
		// it, because the destination is what will write there next.
		Row->LiveConsumers = InOutDestination.PredictedConsumers;
		Row->OwnerId = InOutDestination.OwnerId.GetDisplayIndex();

		const int32 RowIndex = InOutSource.RowIndex;

		InOutDestination.RowIndex = RowIndex;
		InOutDestination.Generation = InOutSource.Generation;
		MarkRowIfRetained(InOutDestination);

		InOutSource.RowIndex = INDEX_NONE;
		InOutSource.Generation = 0;
	}

	void FAudioBufferTable::Release(FAudioBufferHandle& InOutHandle)
	{
		// Reported before the handle is cleared. FindLiveRow answers absent for a foreign handle now, so
		// without this a release against the wrong table would quietly drop the handle's reference to a live
		// row in the table that did issue it, and leave that row held until its own sweep.
		if (InOutHandle.IsBound() && !OwnsHandle(InOutHandle))
		{
			ensureMsgf(false,
				TEXT("Releasing a handle this table did not issue: handle names id %llu, this table is id %llu."),
				static_cast<unsigned long long>(InOutHandle.GetTableId()), static_cast<unsigned long long>(GetTableId()));

			return;
		}

		FAudioBufferRow* Row = FindLiveRow(InOutHandle);
		const int32 RowIndex = InOutHandle.RowIndex;

		// The table binding and the predicted count survive: a handle is issued once at bind and
		// writes again next block. Only its reference to this row goes.
		InOutHandle.RowIndex = INDEX_NONE;
		InOutHandle.Generation = 0;

		if (Row == nullptr)
		{
			return;
		}

		// Only the share count moves. A released handle's unrun consumers stay in the row's total, so a
		// row someone forwarded and then dropped early recycles on the last holder rather than the last
		// read - late, but never early. Subtracting the handle's contribution instead would recycle
		// under a reader whenever some of that handle's consumers had already run, and the row does not
		// record which ones those were.
		if (--Row->ShareCount <= 0)
		{
			RecycleRow(RowIndex);
		}
	}

	void FAudioBufferTable::NotifyConsumerFinished(const FAudioBufferHandle& InHandle)
	{
		// Unset, not "no consumers" - counting down from a number nobody populated would recycle on a
		// guess, and the first consumer to finish would take the row out from under all the others.
		if (InHandle.GetPredictedConsumers() == 0)
		{
			return;
		}

		FAudioBufferRow* Row = FindLiveRow(InHandle);
		if (Row == nullptr)
		{
			return;
		}

		if (--Row->LiveConsumers <= 0)
		{
			RecycleRow(InHandle.RowIndex);
		}
	}

	bool FAudioBufferTable::IsResident(const FAudioBufferHandle& InHandle) const
	{
		const FAudioBufferRow* Row = FindLiveRow(InHandle);
		return Row != nullptr && Row->IsResident();
	}

	bool FAudioBufferTable::IsStale(const FAudioBufferHandle& InHandle) const
	{
		// A foreign handle is not stale, it is not ours - same answer as FindLiveRow gives it.
		if (!OwnsHandle(InHandle))
		{
			return false;
		}

		// Never materialized is absent, not stale. The two are only worth separating in diagnostics -
		// every read path treats them alike.
		if (!InHandle.IsBound() || !InHandle.HasRow())
		{
			return false;
		}

		return Rows[InHandle.RowIndex].Generation != InHandle.Generation;
	}

	int32 FAudioBufferTable::GetLiveConsumers(const FAudioBufferHandle& InHandle) const
	{
		const FAudioBufferRow* Row = FindLiveRow(InHandle);
		return Row != nullptr ? Row->LiveConsumers : 0;
	}

	int32 FAudioBufferTable::GetShareCount(const FAudioBufferHandle& InHandle) const
	{
		const FAudioBufferRow* Row = FindLiveRow(InHandle);
		return Row != nullptr ? Row->ShareCount : 0;
	}

	int32 FAudioBufferTable::AllocateRow(const EAudioBufferInit InInit)
	{
		const SIZE_T NumBytes = GetRowBytes();
		const bool bReused = !WarmSamples.IsEmpty();
		float* Samples = bReused ? WarmSamples.Pop(EAllowShrinking::No).Release() : static_cast<float*>(AudioBufferMemory::Malloc(NumBytes));
		check(Samples != nullptr);
		UnpublishedResidentBytes += static_cast<int64>(NumBytes);
		UnpublishedPeakBytes = FMath::Max(UnpublishedPeakBytes, UnpublishedResidentBytes);
		if (!bReused)
		{
			++UnpublishedNumAllocations;
		}

		if (InInit == EAudioBufferInit::Zeroed)
		{
			FMemory::Memzero(Samples, NumBytes);
		}
#if !UE_BUILD_SHIPPING
		else if (AudioBufferLifetimePrivate::bPoisonRecycledRows)
		{
			// A node that asks for Uninitialized and then reads a frame it didn't write reads NaN, not the last user's audio.
			ArraySetToConstantInplace(MakeArrayView(Samples, NumFrames), BitCast<float>(AudioBufferLifetimePrivate::PoisonBits));
		}
#endif // !UE_BUILD_SHIPPING

		// Claimed after the allocation so a growing row array cannot invalidate a caller's reference.
		const int32 RowIndex = TakeFreeRow();
		FAudioBufferRow& Row = Rows[RowIndex];

		Row.Samples = FAudioBufferSamples(Samples);
		Row.NumFrames = NumFrames;

		if (bReused)
		{
			++NumRowsReused;
		}
		else
		{
			++NumRowsMaterialized;
		}

		Row.ResidentSlot = ResidentRows.Add(RowIndex);
		PeakResidentRows = FMath::Max(PeakResidentRows, ResidentRows.Num());

		return RowIndex;
	}

	int32 FAudioBufferTable::TakeFreeRow()
	{
		if (!FreeRows.IsEmpty())
		{
			return FreeRows.Pop(EAllowShrinking::No);
		}

		// Growing beats failing, and it is free to allow: handles hold indices rather than pointers, so
		// nothing outstanding is invalidated by the reallocation.
		return Rows.AddDefaulted();
	}

	void FAudioBufferTable::RecycleRow(const int32 InRowIndex, FAudioBufferSamples* OutKeptSamples)
	{
		FAudioBufferRow& Row = Rows[InRowIndex];

		// Callers reach this only through a live row, and parking a row twice would hand one index to two
		// handles - so this is enforced rather than tolerated.
		check(Row.IsResident());

#if !UE_BUILD_SHIPPING
		// Here rather than in the allocator, so it holds whether the block is freed or later reused.
		if (AudioBufferLifetimePrivate::bPoisonRecycledRows && Row.Samples.IsValid())
		{
			ArraySetToConstantInplace(Row.GetMutableSamples(), BitCast<float>(AudioBufferLifetimePrivate::PoisonBits));
			if (OutKeptSamples == nullptr)
			{
				PoisonedSamples.Add(MoveTemp(Row.Samples));
			}
		}
#endif // !UE_BUILD_SHIPPING

		if (OutKeptSamples != nullptr)
		{
			*OutKeptSamples = MoveTemp(Row.Samples);
		}

		Row.Samples.Reset();
		UnpublishedResidentBytes -= static_cast<int64>(GetRowBytes());
		Row.NumFrames = 0;

		// Swapped out, so the row moved into this slot has to be told where it now lives.
		const int32 VacatedSlot = Row.ResidentSlot;
		ResidentRows.RemoveAtSwap(VacatedSlot, EAllowShrinking::No);
		if (ResidentRows.IsValidIndex(VacatedSlot))
		{
			Rows[ResidentRows[VacatedSlot]].ResidentSlot = VacatedSlot;
		}
		Row.ResidentSlot = INDEX_NONE;

		Row.LiveConsumers = 0;
		Row.ShareCount = 0;
		Row.OwnerId = FNameEntryId();
		if (RetainedRows.IsValidIndex(InRowIndex))
		{
			RetainedRows[InRowIndex] = false;
		}

		// Nothing is told, and nothing repairs the handles still referring to this row. They compare their
		// generation against this one at next use and read absent, which is the same state as
		// never-written - so no consumer needs a new case, and the next write heals the handle.
		++Row.Generation;

		FreeRows.Add(InRowIndex);
	}

	void FAudioBufferTable::ReleasePoisonedSamples()
	{
#if !UE_BUILD_SHIPPING
		// Empty rather than Reset, so a pooled table keeps no storage for them either.
		PoisonedSamples.Empty();
		PoisonedSamplesBeforeLastSweep.Empty();
#endif // !UE_BUILD_SHIPPING
	}

	SIZE_T FAudioBufferTable::GetRowBytes() const
	{
		return static_cast<SIZE_T>(NumFrames) * sizeof(float);
	}
}

#undef UE_AUDIO_BUFFER_COUNTERS
