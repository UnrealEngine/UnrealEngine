// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/BitArray.h"
#include "RendererPrivateUtils.h"
#include "RHIFwd.h"
#include "SpanAllocator.h"

namespace UE::SkinningCache
{
	/** A byte range of the skinning cache storage; offsets and sizes are multiples of FStorage::Alignment. */
	struct FBlock
	{
		uint32 Offset = 0;
		uint32 Size = 0;

		bool IsValid() const
		{
			return Size != 0;
		}
	};

	/** Hands out blocks; implemented by FStorage and by fakes in tests. */
	class IBlockSource
	{
	public:
		virtual ~IBlockSource() = default;

		/** Returns an invalid block when no storage is available. */
		virtual FBlock AllocateBlock(FRHICommandListBase& RHICmdList, uint32 Size) = 0;
		virtual void FreeBlock(const FBlock& Block) = 0;
	};

	/**
	 * Every skinning cache entry (raster and ray tracing) lives in one persistent buffer. Where reserved resources are supported it reserves
	 * its address space and commits memory as it grows, so its RHI buffer never changes and ray tracing geometry can point into it; elsewhere
	 * growing reallocates it (block offsets stay valid, the RHI buffer does not).
	 */
	class FStorage final : public IBlockSource
	{
	public:
		static constexpr uint32 Alignment = 32;
		static constexpr uint64 DefaultReservedBytes = uint64(2048) << 20;

		explicit FStorage(uint64 InReservedBytes = DefaultReservedBytes);

		//~ Begin IBlockSource Interface
		virtual FBlock AllocateBlock(FRHICommandListBase& RHICmdList, uint32 Size) override;
		virtual void FreeBlock(const FBlock& Block) override;
		//~ End IBlockSource Interface

		/** [Scene update] Allocates the buffer on first use (before blocks are handed to consumers) and commits memory for every block. */
		void Update(FRDGBuilder& GraphBuilder);

		/** The RHI buffer never changes (ray tracing geometry may point into it). */
		bool HasStableBuffer() const
		{
			return Buffer.IsReserved();
		}

		/** Null before the first Update. */
		FRHIBuffer* GetBuffer() const;
		FRDGBufferRef Register(FRDGBuilder& GraphBuilder) const;

		/** One element after the first Update, for views that hand out vertex buffers. */
		TConstArrayView<FRDGPooledBuffer*> GetPooledBuffers() const
		{
			return MakeArrayView(&PooledBuffer, PooledBuffer ? 1 : 0);
		}

		uint64 GetUsedBytes() const
		{
			return uint64(Allocator.GetSparselyAllocatedSize()) * Alignment;
		}

		uint64 GetCommittedBytes() const;

		/**
		 * Once per plan: consolidates the free spans, advances the compaction interval and returns whether the plan compacts the storage
		 * (mostly holes, or an allocation failed while holes were free). Clears the allocation failure at each decision point.
		 */
		bool DecideCompaction();

	private:
		TPersistentByteAddressBuffer<uint32> Buffer;
		FRDGPooledBuffer* PooledBuffer = nullptr;
		FSpanAllocator Allocator;
		uint64 ReservedBytes = 0;
		uint32 NumPlansSinceCompaction = 0;
		bool bAllocationFailed = false;
	};

	/** Blocks a plan frees; the next plan returns them to their source (renders of the freeing frame can still read them). */
	struct FReleaseList
	{
		struct FBlockRelease
		{
			IBlockSource* Source = nullptr;
			FBlock Block;
		};

		TArray<FBlockRelease> Blocks;

		void AddBlock(IBlockSource& Source, const FBlock& Block)
		{
			if (Block.IsValid())
			{
				Blocks.Add({ .Source = &Source, .Block = Block });
			}
		}

		void ReleaseBlocks()
		{
			for (const FBlockRelease& Release : Blocks)
			{
				Release.Source->FreeBlock(Release.Block);
			}
			Blocks.Reset();
		}
	};

	class FSlotTable
	{
	public:
		struct FEntry
		{
			FBlock Block;
			uint8 CurrentPoseHalf = 0;
			bool bWasSkinnedLastPlan = false;
			bool bHasPose = false;

			bool IsActive() const
			{
				return Block.IsValid();
			}
		};

		static constexpr uint32 MaxActivationBackoff = 64;

		explicit FSlotTable(uint32 InNumEntryBytes)
			: NumEntryBytes(InNumEntryBytes)
		{
		}

		uint32 GetNumSlots() const
		{
			return uint32(Entries.Num());
		}

		uint32 GetNumEntryBytes() const
		{
			return NumEntryBytes;
		}

		uint32 GetNumActive() const
		{
			return NumActive;
		}

		/** The last Apply could not allocate every requested slot (retried after a backoff of up to MaxActivationBackoff plans). */
		bool HasMissingAllocations() const
		{
			return bHasMissing;
		}

		/** Requested slots may stay without an entry: the last Apply could not allocate them, or the backoff is running. */
		bool IsAllocationBlocked() const
		{
			return bHasMissing || NumPlansUntilActivation > 0;
		}

		const FEntry& operator[](uint32 Slot) const
		{
			return Entries[Slot];
		}

		FEntry& operator[](uint32 Slot)
		{
			return Entries[Slot];
		}

		TConstArrayView<FEntry> GetEntries() const
		{
			return Entries;
		}

		/** Slots past NumSlots release their blocks. */
		void SetNumSlots(uint32 NumSlots, IBlockSource& Source, FReleaseList& OutReleases);

		void ReleaseEntries(IBlockSource& Source, FReleaseList& OutReleases);

		template <typename BitAllocatorType>
		void Apply(FRHICommandListBase& RHICmdList, const TBitArray<BitAllocatorType>& Requested, IBlockSource& Source, FReleaseList& OutReleases);

		bool Validate(TArray<FString>& OutErrors) const;

	private:
		TArray<FEntry> Entries;
		uint32 NumEntryBytes = 0;
		uint32 NumActive = 0;
		uint32 ActivationBackoff = 0;
		uint32 NumPlansUntilActivation = 0;
		bool bHasMissing = false;
	};

	template <typename BitAllocatorType>
	void FSlotTable::Apply(FRHICommandListBase& RHICmdList, const TBitArray<BitAllocatorType>& Requested, IBlockSource& Source, FReleaseList& OutReleases)
	{
		const uint32 NumRequestBits = FMath::Min(uint32(Requested.Num()), GetNumSlots());

		// Release the entries of slots no longer requested.
		{
			for (uint32 Slot = 0; Slot < GetNumSlots(); ++Slot)
			{
				FEntry& Entry = Entries[Slot];

				const bool bIsRequested = (Slot < NumRequestBits) && Requested[Slot];
				if (Entry.IsActive() && !bIsRequested)
				{
					OutReleases.AddBlock(Source, Entry.Block);
					Entry = FEntry();
					--NumActive;
				}
			}
		}

		// Allocate entries for requested slots; after a failed allocation, nothing allocates until the backoff has passed.
		{
			const bool bIsDelayed = (NumPlansUntilActivation > 0);
			if (bIsDelayed)
			{
				--NumPlansUntilActivation;
			}

			bHasMissing = false;

			for (TConstSetBitIterator<BitAllocatorType> It(Requested); It; ++It)
			{
				const uint32 Slot = uint32(It.GetIndex());
				if (Slot >= NumRequestBits)
				{
					break;
				}

				FEntry& Entry = Entries[Slot];
				if (Entry.IsActive())
				{
					continue;
				}

				if (!bIsDelayed)
				{
					Entry.Block = Source.AllocateBlock(RHICmdList, NumEntryBytes);
				}

				if (!Entry.IsActive())
				{
					bHasMissing = true;
					break;
				}

				++NumActive;
			}

			// Each failed attempt doubles the backoff; a plan without missing entries resets it.
			if (!bHasMissing)
			{
				ActivationBackoff = 0;
				NumPlansUntilActivation = 0;
			}
			else if (!bIsDelayed)
			{
				ActivationBackoff = FMath::Clamp(ActivationBackoff * 2, 1u, MaxActivationBackoff);
				NumPlansUntilActivation = ActivationBackoff;
			}
		}
	}
}
