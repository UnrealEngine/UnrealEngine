// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "Misc/CoreMiscDefines.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"

namespace Audio
{
	// Allocation hooks, defined elsewhere.
	namespace AudioBufferMemory
	{
		[[nodiscard]] SIGNALPROCESSING_API void* Malloc(SIZE_T InNumBytes);
		SIGNALPROCESSING_API void Free(void* InPtr);
	}
	
	// Custom deleter for unique_ptr so it calls our hooks, above.
	struct FAudioBufferSamplesDeleter
	{
		void operator()(float* InSamples) const
		{
			AudioBufferMemory::Free(InSamples);
		}
	};

	// Unique ptr with Custom deleter (above)
	using FAudioBufferSamples = TUniquePtr<float[], FAudioBufferSamplesDeleter>;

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
			OwnerId = FName();
		}
		
		// handles data.
		uint64 TableId = UnboundTableId;				// [set once]. 
		int32 RowIndex = INDEX_NONE;					// [transient].   		
		int32 Generation = 0;							// [transient]
		int32 PredictedConsumers = 0;					// [set once]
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

	// Table containing the rows (above). Each handle refers by ID to one of these tables.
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
		SIGNALPROCESSING_API FAudioBufferTable(int32 InNumRows, int32 InNumFrames, FName InOwner = NAME_None);

		SIGNALPROCESSING_API ~FAudioBufferTable();

		// Static. Find a table from a list of global ids.
		[[nodiscard]] static SIGNALPROCESSING_API FAudioBufferTable* Find(uint64 InTableId);

		// Factory create a handle. 
		[[nodiscard]] SIGNALPROCESSING_API FAudioBufferHandle CreateHandle(int32 InPredictedConsumers, FName InOwnerId = NAME_None);

		// Get or Create a buffer for WRITING. This should always succede.
		[[nodiscard]] SIGNALPROCESSING_API TArrayView<float> GetOrCreateView(FAudioBufferHandle& InOutHandle, EAudioBufferInit InInit = EAudioBufferInit::Zeroed);

		// Get a buffer for READING. An empty buffer is considered silent.
		[[nodiscard]] SIGNALPROCESSING_API TArrayView<const float> GetView(const FAudioBufferHandle& InHandle) const;

		// Forwards the buffer to another handle, so they both share the row.
		SIGNALPROCESSING_API void Forward(const FAudioBufferHandle& InSource, FAudioBufferHandle& InOutDestination);

		// Can we claim this row (buffer)? It must have nobody sharing or predicted to consume it.
		[[nodiscard]] SIGNALPROCESSING_API bool CanClaim(const FAudioBufferHandle& InHandle) const;

		// Claim the row. Assuming we can claim (see CanClaim), "move" the pointed row (buffer) to the Destinations handles.
		SIGNALPROCESSING_API void Claim(FAudioBufferHandle& InOutSource, FAudioBufferHandle& InOutDestination);

		// Release this handle. This decrements the share count in the row and wipes the handles memory (row index/generation) of this row.
		SIGNALPROCESSING_API void Release(FAudioBufferHandle& InOutHandle);

		// Recycle ALL rows. (Sweeping) This called in between graph executes and is what frees any allocactions (that aren't marked persistent)
		SIGNALPROCESSING_API void RecycleAllRows();

		// Called by graph topology logic when a buffer has been consumed (read) by a node. When actively tracking consumers this decrements the live consumers on the row.
		SIGNALPROCESSING_API void NotifyConsumerFinished(const FAudioBufferHandle& InHandle);

		// Checks if there's an allocation associated with this handle.
		[[nodiscard]] SIGNALPROCESSING_API bool IsResident(const FAudioBufferHandle& InHandle) const;

		// Checks if the handle points to something, or is stale.
		[[nodiscard]] SIGNALPROCESSING_API bool IsStale(const FAudioBufferHandle& InHandle) const;

		// Checks if this handle is from this table.
		[[nodiscard]] SIGNALPROCESSING_API bool OwnsHandle(const FAudioBufferHandle& InHandle) const;

		// Returns the live consumer count for this handle in the row. If its valid.
		[[nodiscard]] SIGNALPROCESSING_API int32 GetLiveConsumers(const FAudioBufferHandle& InHandle) const;

		// Returns the share count for this handle in the row. If its valid.
		[[nodiscard]] SIGNALPROCESSING_API int32 GetShareCount(const FAudioBufferHandle& InHandle) const;

		// Returns the ID of this table. Same ID that's used in the static "Find" call above. 0 is not registered
		[[nodiscard]] uint64 GetTableId() const
		{
			return TableId;
		}

		// Name of the graph this table serves. None if nobody said.
		[[nodiscard]] FName GetOwner() const
		{
			return Owner;
		}

		// If the table is registered. (i.e. has an ID).
		[[nodiscard]] bool IsRegistered() const
		{
			return TableId != 0;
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
		[[nodiscard]] const FAudioBufferRow* FindLiveRow(const FAudioBufferHandle& InHandle) const;
		[[nodiscard]] FAudioBufferRow* FindLiveRow(const FAudioBufferHandle& InHandle);

		/** Copies a shared row so this handle can write without the other holders seeing it. */
		[[nodiscard]] TArrayView<float> CloneForWrite(FAudioBufferHandle& InOutHandle);

		/** Allocates samples and claims a row to hold them. Leaves the counts to the caller. */
		[[nodiscard]] int32 AllocateRow(EAudioBufferInit InInit);

		[[nodiscard]] int32 TakeFreeRow();

		/** Frees the samples, bumps the generation so outstanding handles read absent, and parks the row. */
		void RecycleRow(int32 InRowIndex);

		[[nodiscard]] SIZE_T GetRowBytes() const;

		/**
		 * Not const, because it is assigned at the end of the constructor rather than in the init list:
		 * registering publishes this table to every other thread, and a half-built one must not be
		 * reachable.
		 */
		uint64 TableId = 0;

		const int32 NumFrames;

		// For the residency log line only.
		const FName Owner;

		TArray<FAudioBufferRow> Rows;

		// A partition of Rows outside AllocateRow's body, and both unordered - nothing here cares which row
		// serves which vertex.
		TArray<int32> FreeRows;
		TArray<int32> ResidentRows;

		int32 PeakResidentRows = 0;
		int32 NumClones = 0;

		/** What the caller asked for, so growth beyond it can be reported rather than merely tolerated. */
		int32 InitialNumRows = 0;

		int32 NumRowsMaterialized = 0;
		int32 NumBlocks = 0;
	};
}
