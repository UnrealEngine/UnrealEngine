// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <atomic>

#include "Containers/Array.h"
#include "Containers/BitArray.h"
#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "Misc/AssertionMacros.h"
#include "Misc/CoreMiscDefines.h"
#include "Templates/UnrealTemplate.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"

namespace Audio
{
	// Allocation hooks, defined elsewhere.
	namespace AudioBufferMemory
	{
		[[nodiscard]] SIGNALPROCESSING_API void* Malloc(const SIZE_T InNumBytes);
		SIGNALPROCESSING_API void Free(void* InPtr);

		/** Where rows of one size come from, looked up once so each row skips it. Carries no thread state. */
		struct FRowSource
		{
			int32 Index = INDEX_NONE;
		};

		/** The source for rows of InNumBytes, fixed to whatever au.AudioBuffer.UseRowPool says now. Any thread. */
		[[nodiscard]] SIGNALPROCESSING_API FRowSource GetRowSource(const SIZE_T InNumBytes);

		/** Malloc without the size lookup. InNumBytes must be the size InSource was looked up for. Free as usual. */
		[[nodiscard]] SIGNALPROCESSING_API void* Malloc(const FRowSource InSource, const SIZE_T InNumBytes);

		/** Row sample bytes resident across every table. Cheap enough to read every block; exact between blocks, behind mid-block until each table publishes. Zero in shipping. */
		[[nodiscard]] SIGNALPROCESSING_API int64 GetResidentBytes();

		// Sample blocks tables kept at their last block boundary for reuse, not resident in any row. Not in GetResidentBytes or
		// the peak and bound below, so a memory ceiling is resident + warm.
		[[nodiscard]] SIGNALPROCESSING_API int64 GetWarmBytes();

		/** Rows allocated across every table since startup, so a reader can diff it per block. Zero in shipping. */
		[[nodiscard]] SIGNALPROCESSING_API uint64 GetNumAllocations();

		/**
		 * The most row sample bytes resident at once since the last call, which restarts it from now. Exact when tables run one
		 * at a time, and a floor when they run in parallel. Zero in shipping.
		 */
		[[nodiscard]] SIGNALPROCESSING_API int64 ConsumePeakResidentBytes();

		/**
		 * A ceiling on the same peak: resident bytes at the last call plus each table's highest rise since, as if they all
		 * peaked together. A table that sweeps several times between calls counts once. Read it between blocks, while no
		 * table is mid-block. Zero in shipping.
		 */
		[[nodiscard]] SIGNALPROCESSING_API int64 ConsumePeakResidentBound();

		/** Row pool takes and gives on its shared lists since the last call, which restarts the count. Zero in shipping or without the pool. */
		[[nodiscard]] SIGNALPROCESSING_API uint64 ConsumePoolSharedOps();

		/** Rows the heap served because a reclaim or a carve held their list, since the last call. Zero in shipping or without the pool. */
		[[nodiscard]] SIGNALPROCESSING_API uint64 ConsumePoolHeapFallbacks();

		/** Row takes that waited for another thread's carve, since the last call. Zero in shipping or without the pool. */
		[[nodiscard]] SIGNALPROCESSING_API uint64 ConsumePoolLockWaits();

#if !UE_BUILD_SHIPPING
		/** Holds the pool's list for InNumBytes as a reclaim does, until called again with false. Does nothing without the pool. */
		SIGNALPROCESSING_API void HoldPoolListAsReclaimForTest(const SIZE_T InNumBytes, const bool bInHold);

		/** Background reclaims ReclaimPoolIfDue has launched since startup. Zero without the pool. */
		[[nodiscard]] SIGNALPROCESSING_API uint64 GetPoolReclaimLaunchesForTest();
#endif

		/** Page bytes the row pool holds, rows in use or free. Pages stay until a trim frees them, cvar or no. Zero without the pool. */
		[[nodiscard]] SIGNALPROCESSING_API int64 GetPoolPageBytes();

		/** Row pool slot bytes out of its free lists. Zero without the pool. */
		[[nodiscard]] SIGNALPROCESSING_API int64 GetPoolBytesOut();

		/** Decommits pool pages with no row out, as the pool's periodic reclaim does. Returns the bytes freed. Any thread. */
		SIGNALPROCESSING_API int64 ReclaimPool();

		/** Starts ReclaimPool on a background task if au.AudioBuffer.RowPool.ReclaimSeconds has passed. Cheap enough for every block. Any thread. */
		SIGNALPROCESSING_API void ReclaimPoolIfDue();
	}
	
	// Custom deleter for unique_ptr so it calls our hooks, above.
	struct FAudioBufferSamplesDeleter
	{
		void operator()(float* InSamples) const
		{
			// TUniquePtr runs its deleter unconditionally and a non-resident row holds null, so the hook
			// would see it. GMalloc tolerates that; a block pool should not have to.
			if (InSamples != nullptr)
			{
				AudioBufferMemory::Free(InSamples);
			}
		}
	};

	// Unique ptr with Custom deleter (above)
	using FAudioBufferSamples = TUniquePtr<float[], FAudioBufferSamplesDeleter>;

	enum class ERecycleRows : uint8
	{
		All,

		/** Spares rows a retained handle is bound to. */
		KeepRetained,
	};

	enum class EAudioBufferInit : uint8
	{
		/**
		 * A recycled row still holds the previous user's audio, so this is the default.
		 *
		 * It is not free. One row is NumFrames * sizeof(float) of memset, so a twelve-channel container
		 * pays it twelve times a block - 23 KB at 480 frames. Anything that overwrites every frame it was
		 * handed should ask for Uninitialized instead.
		 */
		Zeroed,

		/** Only where every frame is provably written before it is read. */
		Uninitialized,
	};


	class FAudioBufferHandle
	{
	public:
		// Default handles, these are just silent.
		FAudioBufferHandle() = default;

		// Copying disallowed by design.
		FAudioBufferHandle(const FAudioBufferHandle&) = delete;
		FAudioBufferHandle& operator=(const FAudioBufferHandle&) = delete;

		// Moves allowed.
		FAudioBufferHandle(FAudioBufferHandle&& InOther)
			: TableId(InOther.TableId)
			, RowIndex(InOther.RowIndex)
			, Generation(InOther.Generation)
			, PredictedConsumers(InOther.PredictedConsumers)
			, bRetained(InOther.bRetained)
			, OwnerId(InOther.OwnerId)
		{
			InOther.Forget();
		}

		// Moves allowed. Overwriting a live handle strands its row until the next sweep, which is what the
		// sweep is for - the handle is a weak reference and deliberately has no destructor.
		FAudioBufferHandle& operator=(FAudioBufferHandle&& InOther)
		{
			if (this != &InOther)
			{
				TableId = InOther.TableId;
				RowIndex = InOther.RowIndex;
				Generation = InOther.Generation;
				PredictedConsumers = InOther.PredictedConsumers;
				bRetained = InOther.bRetained;
				OwnerId = InOther.OwnerId;
				InOther.Forget();
			}
			return *this;
		}

		// Bound to a table?
		[[nodiscard]] bool IsBound() const
		{
			return TableId != UnboundTableId;
		}

		// Returns the table id if its bound, 0 otherwise
		[[nodiscard]] uint64 GetTableId() const
		{
			return TableId;
		}

		// Points at a Row?
		[[nodiscard]] bool HasRow() const
		{
			return RowIndex != INDEX_NONE;
		}

		// Any predicted consumers for this handle? 0 is opt out.
		[[nodiscard]] int32 GetPredictedConsumers() const
		{
			return PredictedConsumers;
		}

		// Name the host gave this handle. Diagnostics only, and not required to be unique.
		[[nodiscard]] FName GetOwnerId() const
		{
			return OwnerId;
		}

	private:
		friend class FAudioBufferTable;

		static constexpr uint64 UnboundTableId = 0;

		void Forget()
		{
			TableId = UnboundTableId;
			RowIndex = INDEX_NONE;
			Generation = 0;
			PredictedConsumers = 0;
			bRetained = false;
			OwnerId = FName();
		}
		
		// handles data.
		uint64 TableId = UnboundTableId;				// [set once]. 
		int32 RowIndex = INDEX_NONE;					// [transient].   		
		int32 Generation = 0;							// [transient]
		int32 PredictedConsumers = 0;					// [set at creation, or by FAudioBufferTable::SetPredictedConsumers]
		bool bRetained = false;							// [set by FAudioBufferTable::SetRetained]
		FName OwnerId;									// [set once]
	};
	
	class FAudioBufferRow
	{
	public:
		// Get the allocation.
		[[nodiscard]] TArrayView<const float> GetSamples() const
		{
			return MakeArrayView(Samples.Get(), NumFrames);
		}

		// Have we got an allocation?
		[[nodiscard]] bool IsResident() const
		{
			return Samples.IsValid();
		}

		/** Total across every handle referring to this row, less the consumers that have already run. */
		[[nodiscard]] int32 GetLiveConsumers() const
		{
			return LiveConsumers;
		}

		[[nodiscard]] int32 GetShareCount() const
		{
			return ShareCount;
		}

		[[nodiscard]] int32 GetGeneration() const
		{
			return Generation;
		}

		// Name of whoever wrote this row. Name only, no number - the row stores the name table entry, not a whole FName.
		[[nodiscard]] FName GetOwnerId() const
		{
			return FName::CreateFromDisplayId(OwnerId, NAME_NO_NUMBER_INTERNAL);
		}

	private:
		friend class FAudioBufferTable;

		[[nodiscard]] TArrayView<float> GetMutableSamples()
		{
			return MakeArrayView(Samples.Get(), NumFrames);
		}

		FAudioBufferSamples Samples;

		// Number of frames (samples) in the allocation. 
		int32 NumFrames = 0;

		// live > 1 means another reader is still coming, and it would see your in-place write.
		int32 LiveConsumers = 0;
		
  		// share > 1 means another handle names the row now, and it would see your in-place write.
  		int32 ShareCount = 0;
	
		// Generation ID. Bumping this will invalidate any handles pointing to this slot at the current generational ID. Similar to weak-object-ptr		
		// This is per slot, so we can invalidate the slot mid-graph execute if we want.
		int32 Generation = 1;

		/**
		 * Where this row sits in the table's resident list, or INDEX_NONE while absent. Carried here so
		 * leaving that list is O(1) rather than a search, which is what keeps the block-boundary sweep
		 * proportional to what is resident instead of what was declared.
		 */
		int32 ResidentSlot = INDEX_NONE;

		// Whichever handle currently owns this slot. Entry id, not FName: 4 bytes in every config, so the row stays in budget.
		FNameEntryId OwnerId;
	};

	// Number of on stack channels we can return without hitting the heap.
	inline constexpr int32 MaxStackAudioBufferChannels = 16;

	// Stack container for returning const (read) handles.
	template<int32 MaxInlineChannels = MaxStackAudioBufferChannels>
	using TStackAudioBufferHandles = TArray<const FAudioBufferHandle*, TInlineAllocator<MaxInlineChannels>>;

	// Stack container for returning write handles.
	template<int32 MaxInlineChannels = MaxStackAudioBufferChannels>
	using TStackAudioBufferWriteHandles = TArray<FAudioBufferHandle*, TInlineAllocator<MaxInlineChannels>>;

	// Table containing the rows (above). Each handle refers by ID to one of these tables.
	//
	// A table obtained through FAudioBufferTableRef is never destroyed, so a holder outliving it reads a
	// different id rather than freed memory, and returning one invalidates every handle it issued. Both must
	// hold however such tables are kept alive. Neither applies to a table built directly - the constructor
	// is public for tests, and destroying one while a handle still names it is an ordinary dangling read.
	class FAudioBufferTable
	{
	public:
		// No moves or copies.
		UE_NONCOPYABLE(FAudioBufferTable)

		/**
		 * @param InNumRows  Rows to pre-size. Metadata only - no samples are allocated until something
		 *                   writes. The table grows rather than failing if this is too low.
		 * @param InNumFrames Frames in every row.
		 * @param InOwner    What the host calls this graph. Only for the residency log line.
		 */
		SIGNALPROCESSING_API FAudioBufferTable(const int32 InNumRows, const int32 InNumFrames, const FName InOwner = NAME_None);

		SIGNALPROCESSING_API ~FAudioBufferTable();


		// Factory create a handle. 
		[[nodiscard]] SIGNALPROCESSING_API FAudioBufferHandle CreateHandle(const int32 InPredictedConsumers, const FName InOwnerId = NAME_None) const;

		// For holders that mint their handles before the builder has counted their consumers. Takes effect from
		// the next row allocation: a live row keeps the count it was allocated with until the sweep recycles it.
		static void SetPredictedConsumers(FAudioBufferHandle& InOutHandle, const int32 InPredictedConsumers)
		{
			InOutHandle.PredictedConsumers = InPredictedConsumers;
		}

		// Get or Create a buffer for WRITING. Empty only when there is nothing to write through: the table
		// has been given back, or the handle belongs to another one.
		[[nodiscard]] SIGNALPROCESSING_API TArrayView<float> GetOrCreateView(FAudioBufferHandle& InOutHandle, EAudioBufferInit InInit = EAudioBufferInit::Zeroed);

		// Get a buffer for READING. An empty buffer is considered silent.
		//
		// Inline because this is the per-block read path and its callers live in other modules, so out of
		// line it is a cross-DLL call wrapping two loads and a compare.
		[[nodiscard]] TArrayView<const float> GetView(const FAudioBufferHandle& InHandle) const
		{
			const FAudioBufferRow* Row = FindLiveRow(InHandle);
			return Row != nullptr ? Row->GetSamples() : TArrayView<const float>();
		}

		// Forwards the buffer to another handle, so they both share the row.
		SIGNALPROCESSING_API void Forward(const FAudioBufferHandle& InSource, FAudioBufferHandle& InOutDestination);

		// Can we claim this row (buffer)? It must have nobody sharing or predicted to consume it.
		[[nodiscard]] SIGNALPROCESSING_API bool CanClaim(const FAudioBufferHandle& InHandle) const;

		// Claim the row. Assuming we can claim (see CanClaim), "move" the pointed row (buffer) to the Destinations handles.
		SIGNALPROCESSING_API void Claim(FAudioBufferHandle& InOutSource, FAudioBufferHandle& InOutDestination);

		// Release this handle. This decrements the share count in the row and wipes the handles memory (row index/generation) of this row.
		SIGNALPROCESSING_API void Release(FAudioBufferHandle& InOutHandle);

		/**
		 * The block boundary, and it must stay the first thing in a block: between-block readers of graph outputs run before it.
		 * Every row is recycled, so every handle reads absent. With au.AudioBuffer.WarmRows, their samples are kept for this
		 * block's allocations instead of going back to the pool, and any left by the next boundary go then.
		 * KeepRetained is for a host returning rows at the end of a block: it spares the retained rows and is not a block boundary,
		 * so NumBlocks and the poisoned rows' age are left to the next All.
		 */
		SIGNALPROCESSING_API void RecycleAllRows(const ERecycleRows InRecycle = ERecycleRows::All);

		// Every row and every kept block, for a generator that has stopped or reset and won't reach another boundary soon.
		// Driving thread only.
		SIGNALPROCESSING_API void ReleaseAllRows();

		// Only the kept blocks, for a generator that has finished: the host can still read its last block's outputs.
		// Driving thread only.
		SIGNALPROCESSING_API void ReleaseWarmRows();

		/**
		 * Keeps the rows this handle is bound to after the block ends, for a reader outside the graph, so
		 * RecycleAllRows(KeepRetained) leaves them for the next RecycleAllRows to free. Covers the row it holds now and every row it is bound to later. Clearing it only affects later binds: a row already kept stays
		 * kept until the next RecycleAllRows, since another flagged handle may share it.
		 */
		SIGNALPROCESSING_API void SetRetained(FAudioBufferHandle& InOutHandle, const bool bInRetained = true);

		/**
		 * Adds this table's row allocations and frees since the last call to AudioBufferMemory's process-wide counters. The
		 * sweep, Return and destruction call it; a host calls it at the end of each block so the counters are exact between blocks.
		 */
		SIGNALPROCESSING_API void PublishCounters();

		// Called by graph topology logic when a buffer has been consumed (read) by a node. When actively tracking consumers this decrements the live consumers on the row.
		SIGNALPROCESSING_API void NotifyConsumerFinished(const FAudioBufferHandle& InHandle);

		// Checks if there's an allocation associated with this handle.
		[[nodiscard]] SIGNALPROCESSING_API bool IsResident(const FAudioBufferHandle& InHandle) const;

		// Checks if the handle points to something, or is stale.
		[[nodiscard]] SIGNALPROCESSING_API bool IsStale(const FAudioBufferHandle& InHandle) const;

		// Checks if this handle is from this table.
		[[nodiscard]] bool OwnsHandle(const FAudioBufferHandle& InHandle) const
		{
			return InHandle.IsBound() && InHandle.TableId == GetTableId();
		}

		// Returns the live consumer count for this handle in the row. If its valid.
		[[nodiscard]] SIGNALPROCESSING_API int32 GetLiveConsumers(const FAudioBufferHandle& InHandle) const;

		// Returns the share count for this handle in the row. If its valid.
		[[nodiscard]] SIGNALPROCESSING_API int32 GetShareCount(const FAudioBufferHandle& InHandle) const;

		// Zero once the table has been given back.
		[[nodiscard]] uint64 GetTableId() const
		{
			return TableId.load(std::memory_order_acquire);
		}

		// Name of the graph this table serves. None if nobody said.
		[[nodiscard]] FName GetOwner() const
		{
			return Owner;
		}

		// Has an id, so it can issue handles. A table that has been given back has neither.
		[[nodiscard]] bool IsActive() const
		{
			return GetTableId() != 0;
		}

		// Returns the number of (sample) frames each buffer holds, when there's an allocation.
		[[nodiscard]] int32 GetNumFrames() const
		{
			return NumFrames;
		}

		// Return total number of rows. This is worse case allocations.
		[[nodiscard]] int32 GetNumRows() const
		{
			return Rows.Num();
		}

		[[nodiscard]] int32 GetNumResidentRows() const
		{
			return ResidentRows.Num();
		}

		/** Sample blocks kept at the last boundary and not yet reused. Not rows: nothing can read them. */
		[[nodiscard]] int32 GetNumWarmRows() const
		{
			return WarmSamples.Num();
		}

		/** Rows that took a kept block rather than a fresh allocation. GetNumRowsMaterialized counts only the latter. */
		[[nodiscard]] int32 GetNumRowsReused() const
		{
			return NumRowsReused;
		}

		/**
		 * The most rows resident at once over this table's life. Rows declared against peak observed is
		 * the measurement that says whether a bind-time liveness pass would be worth building.
		 */
		[[nodiscard]] int32 GetPeakResidentRows() const
		{
			return PeakResidentRows;
		}

		/** Writes that landed on a shared row and had to copy it. The one cost here with no local cause. */
		[[nodiscard]] int32 GetNumClones() const
		{
			return NumClones;
		}

		/**
		 * Every row allocation over this table's life, recycled ones counted again each time.
		 *
		 * Divided by GetNumBlocks this is **the number the whole design is judged on**: rows materialized
		 * per block, times NumFrames times sizeof(float), is the per-block allocation churn that sparsity
		 * exists to remove. Peak residency says how much is held at once; this says how much moves.
		 */
		[[nodiscard]] int32 GetNumRowsMaterialized() const
		{
			return NumRowsMaterialized;
		}

		/** Block-boundary sweeps. Zero until something calls RecycleAllRows, which is itself worth knowing. */
		[[nodiscard]] int32 GetNumBlocks() const
		{
			return NumBlocks;
		}

		/**
		 * Rows added beyond the count the table was constructed with.
		 *
		 * Growth is free of correctness consequences - handles hold indices, so nothing outstanding is
		 * invalidated - but it reallocates on the render thread, and it says the pre-size was wrong. After
		 * one block with nothing recycling, the declared count plus this *is* the graph's real buffer count.
		 */
		[[nodiscard]] int32 GetNumRowsGrown() const
		{
			return Rows.Num() - InitialNumRows;
		}

		/** Diagnostics. Prefer the handle-taking queries above; this is for dumps and tests. */
		[[nodiscard]] const FAudioBufferRow& GetRow(int32 InRowIndex) const
		{
			return Rows[InRowIndex];
		}

	private:
		/** Null when the handle refers to no live row, so every query collapses to one lookup. */
		[[nodiscard]] const FAudioBufferRow* FindLiveRow(const FAudioBufferHandle& InHandle) const
		{
			if (!InHandle.IsBound() || !InHandle.HasRow())
			{
				return nullptr;
			}

			// A foreign handle reads absent rather than indexing Rows, and does so quietly. It has to be a
			// branch and not an assert: generations restart at 1 on every lease, so with checks compiled out
			// such a handle could match a fresh row and return the next graph's audio, or index past a
			// shorter Rows. And quiet because this is the supported case - a holder outliving its table
			// reads absent, on the render thread - which a holder cannot reliably avoid either, since its
			// own id compare and the one in here are separate loads with a Return possible between them.
			// The write path is where a foreign handle is a mistake worth reporting.
			if (!OwnsHandle(InHandle))
			{
				return nullptr;
			}

			const FAudioBufferRow& Row = Rows[InHandle.RowIndex];
			return Row.Generation == InHandle.Generation ? &Row : nullptr;
		}

		[[nodiscard]] FAudioBufferRow* FindLiveRow(const FAudioBufferHandle& InHandle)
		{
			return const_cast<FAudioBufferRow*>(AsConst(*this).FindLiveRow(InHandle));
		}

		// The pool, reachable only through FAudioBufferTableRef. A raw owning pointer is not something to
		// hand out: it compiles with delete, and deleting a pooled table leaves the free list dangling.
		friend class FAudioBufferTableRef;

		[[nodiscard]] static SIGNALPROCESSING_API FAudioBufferTable* Acquire(const int32 InNumRows, const int32 InNumFrames, const FName InOwner);

		// Takes the id the caller was handed, because a table alone does not identify a lease.
		static SIGNALPROCESSING_API void Return(FAudioBufferTable* InTable, uint64 InLeaseId);

		/** Copies a shared row so this handle can write without the other holders seeing it. */
		[[nodiscard]] TArrayView<float> CloneForWrite(FAudioBufferHandle& InOutHandle);

		// Leaves the counts to the caller.
		[[nodiscard]] int32 AllocateRow(EAudioBufferInit InInit);

		[[nodiscard]] int32 TakeFreeRow();

		// Bumps the generation, so outstanding handles read absent. Given OutKeptSamples, the row's block goes there
		// instead of back to the pool.
		void RecycleRow(int32 InRowIndex, FAudioBufferSamples* OutKeptSamples = nullptr);

		void RecycleUnretainedRows();

		// Every path that binds a row to a handle ends here, so a retained handle cannot pick up a row the sweep would take.
		void MarkRowIfRetained(const FAudioBufferHandle& InHandle);

		[[nodiscard]] SIZE_T GetRowBytes() const;

		// Every resident row and every kept block, without counting a block boundary.
		void ReleaseAllRowSamples();

		// Back to the pool, for the boundary's kept blocks that nothing reused.
		void ReleaseWarmSamples();

		// Frees the blocks au.AudioBuffer.PoisonRecycledRows kept.
		void ReleasePoisonedSamples();

		// The id is fresh, so handles from the previous graph go stale.
		void Reinitialize(int32 InNumRows, int32 InNumFrames, FName InOwner);

		// Called from Return as well as the destructor, which a pooled table never reaches.
		void LogResidency() const;

		// Monotonic and never reused, so an id compare is the whole staleness test - no slot to be retaken,
		// no ABA. Zero means the table has been given back. Atomic because that compare is cross-thread by
		// design, read while rendering and written when a voice stops.
		//
		// Release/acquire rather than relaxed so that a reader seeing a new id also sees the rows and frame
		// count Reinitialize rebuilt under it. Note what this does NOT buy: a reader that has already passed
		// the compare can still be inside the table when Return frees its samples. No memory order closes
		// that window - refcounting the table does, and that is the deferred leasing work.
		std::atomic<uint64> TableId { 0 };

		// Not const: a pooled table is re-armed for the next graph, which may run a different block size.
		int32 NumFrames = 0;

		// For the residency log line only.
		FName Owner;

		TArray<FAudioBufferRow> Rows;

		// A partition of Rows outside AllocateRow's body, and both unordered - nothing here cares which row
		// serves which vertex.
		TArray<int32> FreeRows;
		TArray<int32> ResidentRows;

		// Indexed by row, so the end-of-block sweep is a bit test per resident row. Kept off the row to keep it 32 bytes.
		TBitArray<> RetainedRows;

#if !UE_BUILD_SHIPPING
		// Recycled blocks au.AudioBuffer.PoisonRecycledRows keeps alive, filled with NaN: those recycled since the last
		// sweep, and those recycled before it. Empty with the cvar off. They only age out at a sweep, so a table that is
		// never swept keeps them until Reinitialize or Return.
		TArray<FAudioBufferSamples> PoisonedSamples;
		TArray<FAudioBufferSamples> PoisonedSamplesBeforeLastSweep;
#endif // !UE_BUILD_SHIPPING

		int32 PeakResidentRows = 0;
		int32 NumClones = 0;

		/** What the caller asked for, so growth beyond it can be reported rather than merely tolerated. */
		int32 InitialNumRows = 0;

		int32 NumRowsMaterialized = 0;
		int32 NumRowsReused = 0;

		// Last boundary's row samples, taken by AllocateRow before it mallocs. A stack, so the most recently used goes first.
		TArray<FAudioBufferSamples> WarmSamples;
		int32 NumBlocks = 0;

		// Kept per table and published in one go, because several render threads adding to shared counters per row cost more
		// than the rows did. Only the thread driving the table touches them. The process-wide counters lag by whatever this
		// table has done since the last publish.
		int64 UnpublishedResidentBytes = 0;
		int64 PublishedWarmBytes = 0;
		int64 UnpublishedNumAllocations = 0;
		int64 UnpublishedPeakBytes = 0;
		// For the peak ceiling: this table's resident bytes as published, and its highest rise over them since the window
		// started, so far and as already added.
		int64 PublishedResidentBytes = 0;
		int64 PeakWindowStartBytes = 0;
		int64 PeakWindowRise = 0;
		int64 PeakWindowCounted = 0;
		uint32 PeakWindow = 0;

		// Tests build tables directly, and returning one of those would hand the pool an object it does not
		// own and cannot keep alive. Only a table the pool made may go back into it.
		bool bFromPool = false;
	};

	// What a host holds for as long as it is rendering, and the only way to get a table from the pool.
	//
	// Remembers the id it was handed as well as the table, because a table alone does not identify a lease:
	// a returned table gets a fresh id on its next Acquire, so a second Return through a pointer somebody
	// kept would otherwise pass every check and pull the table out from under whoever holds it now.
	class FAudioBufferTableRef
	{
	public:
		FAudioBufferTableRef() = default;

		[[nodiscard]] static SIGNALPROCESSING_API FAudioBufferTableRef Acquire(const int32 InNumRows, const int32 InNumFrames, const FName InOwner = NAME_None);

		~FAudioBufferTableRef()
		{
			Reset();
		}

		FAudioBufferTableRef(const FAudioBufferTableRef&) = delete;
		FAudioBufferTableRef& operator=(const FAudioBufferTableRef&) = delete;

		FAudioBufferTableRef(FAudioBufferTableRef&& InOther)
			: Table(InOther.Table)
			, LeaseId(InOther.LeaseId)
		{
			InOther.Table = nullptr;
			InOther.LeaseId = 0;
		}

		FAudioBufferTableRef& operator=(FAudioBufferTableRef&& InOther)
		{
			if (this != &InOther)
			{
				Reset();

				Table = InOther.Table;
				LeaseId = InOther.LeaseId;
				InOther.Table = nullptr;
				InOther.LeaseId = 0;
			}

			return *this;
		}

		// Gives the table back early. Idempotent.
		SIGNALPROCESSING_API void Reset();

		[[nodiscard]] FAudioBufferTable* Get() const
		{
			return Table;
		}

		[[nodiscard]] FAudioBufferTable* operator->() const
		{
			return Table;
		}

		[[nodiscard]] bool IsValid() const
		{
			return Table != nullptr;
		}

	private:
		FAudioBufferTable* Table = nullptr;
		uint64 LeaseId = 0;
	};
}
