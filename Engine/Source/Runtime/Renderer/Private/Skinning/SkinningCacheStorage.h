// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/BitArray.h"
#include "RendererPrivateUtils.h"
#include "RHIFwd.h"
#include "SpanAllocator.h"

namespace UE::SkinningCache::Layout
{
	/** Entries read by raster draws hold two poses (current and previous); entries only ray traced hold the current one. */
	constexpr uint8 NumRasterPoseHalves = 2;
	constexpr uint8 NumRayTracingPoseHalves = 1;

	inline uint8 SelectNumPoseHalves(bool bIsRasterSlot, bool bIsRayTraceSlot)
	{
		if (bIsRasterSlot)
		{
			return NumRasterPoseHalves;
		}

		return bIsRayTraceSlot ? NumRayTracingPoseHalves : 0;
	}

	inline uint32 GetNumEntryBytes(uint32 NumPoseBytes, uint8 NumPoseHalves)
	{
		return NumPoseHalves * NumPoseBytes;
	}
}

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
		virtual FBlock AllocateBlock(uint32 Size) = 0;

		/**
		 * Allocates without growing the source: returns an invalid block when it does not end within MaxEndBytes,
		 * and a later required size has room for it.
		 */
		virtual FBlock AllocateCommittedBlock(uint32 Size, uint64 MaxEndBytes) = 0;

		virtual void FreeBlock(const FBlock& Block) = 0;
	};

	/** Typed 32-bit words, for storage read through typed views. */
	struct FTypedWordBufferTraits
	{
		static FRDGBufferDesc CreateDesc(uint32 BytesPerElement, uint32 NumElements)
		{
			return FRDGBufferDesc::CreateBufferDesc(BytesPerElement, NumElements);
		}

		static constexpr uint32 OverrideBytesPerElement = 0;
	};

	/** 32-bit words read through raw and typed views: byte address usage without the structured flag, which forbids typed views. */
	struct FRawWordBufferTraits
	{
		static FRDGBufferDesc CreateDesc(uint32 BytesPerElement, uint32 NumElements)
		{
			FRDGBufferDesc Desc = FRDGBufferDesc::CreateByteAddressDesc(BytesPerElement * NumElements);
			EnumRemoveFlags(Desc.Usage, EBufferUsageFlags::StructuredBuffer);
			return Desc;
		}

		static constexpr uint32 OverrideBytesPerElement = 0;
	};

	/**
	 * Blocks in one persistent buffer. Where reserved resources are supported it reserves its address space and commits memory as it grows,
	 * so its RHI buffer never changes; elsewhere growing reallocates it (block offsets stay valid, the RHI buffer does not).
	 */
	template <typename BufferTraits>
	class TStorage final : public IBlockSource
	{
	public:
		static constexpr uint32 Alignment = 32;
		static constexpr bool bRoundsUpToPowerOfTwo = false;
		static constexpr uint64 DefaultReservedBytes = uint64(4096) << 20;

		RENDERER_API explicit TStorage(uint64 InReservedBytes = DefaultReservedBytes, const TCHAR* InName = TEXT("SkinningCache.Vertices"), EBufferUsageFlags InAdditionalUsage = EBufferUsageFlags::None);

		//~ Begin IBlockSource Interface
		RENDERER_API virtual FBlock AllocateBlock(uint32 Size) override;
		RENDERER_API virtual FBlock AllocateCommittedBlock(uint32 Size, uint64 MaxEndBytes) override;
		RENDERER_API virtual void FreeBlock(const FBlock& Block) override;
		//~ End IBlockSource Interface

		/** The buffer size that the current blocks and the added blocks need. */
		class FRequiredSize
		{
		public:
			explicit FRequiredSize(uint64 InNumBytes)
				: NumBytes(InNumBytes)
				, NumBaseBytes(InNumBytes)
			{
			}

			void AddBlocks(uint32 NumBlocks, uint32 NumBlockBytes)
			{
				NumBytes += uint64(NumBlocks) * Align(FMath::Max(NumBlockBytes, 1u), Alignment);
			}

			uint64 GetNumBytes() const
			{
				return NumBytes;
			}

			/** The size without the added blocks. */
			uint64 GetNumBaseBytes() const
			{
				return NumBaseBytes;
			}

		private:
			uint64 NumBytes = 0;
			uint64 NumBaseBytes = 0;
		};

		/**
		 * The size the current blocks need, plus the committed blocks that did not fit since the last ShouldCompact.
		 * Unset for reserved buffers, which commit memory as blocks are allocated.
		 */
		TOptional<FRequiredSize> GetRequiredSize() const;

		bool IsReserved() const
		{
			return Buffer.IsReserved();
		}

		/**
		 * [Scene update] Allocates the buffer on first use (before blocks are handed to consumers) and commits memory for every block.
		 * Sized from RequiredSize when set, instead of the allocator.
		 */
		void Update(FRDGBuilder& GraphBuilder, const TOptional<FRequiredSize>& RequiredSize = {});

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

		uint64 GetAllocatedBytesEnd() const
		{
			return uint64(Allocator.GetMaxSize()) * Alignment;
		}

		/**
		 * Once per plan, before it allocates: consolidates the free spans, advances the compaction interval and returns whether the plan
		 * compacts the storage (mostly holes, or an allocation failed while holes were free). Clears the allocation failure at each
		 * decision point, and the committed blocks that did not fit.
		 */
		bool ShouldCompact();

	private:
		/** Returns INDEX_NONE when the units don't end within MaxEndBytes. */
		int32 AllocateUnits(int32 NumUnits, uint64 MaxEndBytes);

		int32 GetNumNeededWords(uint64 NumAllocatedBytes) const;

		UE::RendererPrivateUtils::Implementation::TPersistentBuffer<uint32, BufferTraits> Buffer;
		FRDGPooledBuffer* PooledBuffer = nullptr;
		FSpanAllocator Allocator;
		uint64 ReservedBytes = 0;
		uint64 NumOverflowBytes = 0;
		uint32 NumPlansSinceCompaction = 0;
		bool bHasAllocationFailure = false;
	};

	using FStorage = TStorage<FRawWordBufferTraits>;
	using FTypedStorage = TStorage<FTypedWordBufferTraits>;

	/**
	 * A buffer of Desc's kind, sized and filled from Elements when the graph executes, so Elements may still be written by setup tasks until then.
	 * Its element count follows the bytes of Elements.
	 */
	template <typename ElementType, typename AllocatorType>
	FRDGBufferRef CreateDeferredUploadBuffer(FRDGBuilder& GraphBuilder, const FRDGBufferDesc& Desc, const TCHAR* Name, const TArray<ElementType, AllocatorType>& Elements)
	{
		const auto GetNumBytes = [&Elements]() -> uint64
		{
			return uint64(Elements.Num()) * sizeof(ElementType);
		};

		const auto GetNumElements = [GetNumBytes, BytesPerElement = Desc.BytesPerElement]()
		{
			return FMath::Max(uint32(GetNumBytes() / BytesPerElement), 1u);
		};

		const auto GetData = [&Elements]() -> const void*
		{
			return Elements.GetData();
		};

		FRDGBufferRef Buffer = GraphBuilder.CreateBuffer(Desc, Name, GetNumElements);
		GraphBuilder.QueueBufferUpload(Buffer, GetData, GetNumBytes);
		return Buffer;
	}

	/** CreateDeferredUploadBuffer as a typed upload buffer of ElementType. */
	template <typename ElementType, typename AllocatorType>
	FRDGBufferRef CreateDeferredUploadBuffer(FRDGBuilder& GraphBuilder, const TCHAR* Name, const TArray<ElementType, AllocatorType>& Elements)
	{
		return CreateDeferredUploadBuffer(GraphBuilder, FRDGBufferDesc::CreateUploadDesc(sizeof(ElementType), 1), Name, Elements);
	}

	/** CreateDeferredUploadBuffer as a structured buffer. */
	template <typename ElementType, typename AllocatorType>
	FRDGBufferRef CreateDeferredStructuredUploadBuffer(FRDGBuilder& GraphBuilder, const TCHAR* Name, const TArray<ElementType, AllocatorType>& Elements)
	{
		return CreateDeferredUploadBuffer(GraphBuilder, FRDGBufferDesc::CreateStructuredUploadDesc(sizeof(ElementType), 1), Name, Elements);
	}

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

	class FSlotEntries
	{
	public:
		struct FEntry
		{
			FBlock Block;
			uint8 NumPoseHalves = 0;
			uint8 CurrentPoseHalf = 0;
			bool bWasSkinnedLastPlan = false;
			bool bHasPose = false;

			bool IsAllocated() const
			{
				return Block.IsValid();
			}

			bool HasPreviousPose() const
			{
				return NumPoseHalves == Layout::NumRasterPoseHalves;
			}
		};

		struct FResizeResult
		{
			/** Some requested slot got no entry (retried after a backoff of up to MaxNumBackoffPlans plans). */
			bool bHasMissingAllocations = false;
			bool bHasMissingRasterEntries = false;
		};

		static constexpr uint32 MaxNumBackoffPlans = 64;

		explicit FSlotEntries(uint32 InNumPoseBytes)
			: NumPoseBytes(InNumPoseBytes)
		{
		}

		uint32 GetNumSlots() const
		{
			return uint32(Entries.Num());
		}

		uint32 GetNumAllocated() const
		{
			return NumAllocated;
		}

		uint32 GetNumAllocatedWithPreviousPose() const
		{
			return NumAllocatedWithPreviousPose;
		}

		/** The entries with a previous pose a plan can allocate when NumInstances instances use NumSlots slots (resizes count: the old block frees later). */
		uint32 GetMaxNumNewEntries(uint32 NumSlots, uint32 NumInstances) const
		{
			const uint32 NumSlotsWithEntry = FMath::Min(NumAllocatedWithPreviousPose, NumSlots);
			return FMath::Min(NumSlots - NumSlotsWithEntry, NumInstances);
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

		/**
		 * Each slot gets an entry of Layout::SelectNumPoseHalves halves; a failed allocation keeps the slot's old entry.
		 * Entries without a raster slot end within MaxCommittedEndBytes.
		 */
		template <typename BitAllocatorType>
		FResizeResult ResizeEntries(
			const TBitArray<BitAllocatorType>& RasterSlots,
			const TBitArray<BitAllocatorType>& RayTraceSlots,
			IBlockSource& Source,
			FReleaseList& OutReleases,
			uint64 MaxCommittedEndBytes = MAX_uint64);

		bool Validate(TArray<FString>& OutErrors) const;

	private:
		void ReleaseEntry(FEntry& Entry, IBlockSource& Source, FReleaseList& OutReleases);

		TArray<FEntry> Entries;
		uint32 NumPoseBytes = 0;
		uint32 NumAllocated = 0;
		uint32 NumAllocatedWithPreviousPose = 0;
		uint32 NumBackoffPlans = 0;
		uint32 NumPlansUntilAllocation = 0;
	};

	template <typename BitAllocatorType>
	FSlotEntries::FResizeResult FSlotEntries::ResizeEntries(
		const TBitArray<BitAllocatorType>& RasterSlots,
		const TBitArray<BitAllocatorType>& RayTraceSlots,
		IBlockSource& Source,
		FReleaseList& OutReleases,
		uint64 MaxCommittedEndBytes)
	{
		// After a failed allocation, nothing allocates until the backoff has passed. Released blocks free only next plan,
		// so releasing and allocating in one pass allocates the same blocks as releasing first.
		const bool bIsDelayed = (NumPlansUntilAllocation > 0);
		if (bIsDelayed)
		{
			--NumPlansUntilAllocation;
		}

		FResizeResult Result;

		for (uint32 Slot = 0; Slot < GetNumSlots(); ++Slot)
		{
			const bool bIsRasterSlot = (int32(Slot) < RasterSlots.Num()) && RasterSlots[Slot];
			const bool bIsRayTraceSlot = (int32(Slot) < RayTraceSlots.Num()) && RayTraceSlots[Slot];
			const uint8 NumPoseHalves = Layout::SelectNumPoseHalves(bIsRasterSlot, bIsRayTraceSlot);

			FEntry& Entry = Entries[Slot];
			if (Entry.NumPoseHalves == NumPoseHalves)
			{
				continue;
			}

			if (NumPoseHalves == 0)
			{
				ReleaseEntry(Entry, Source, OutReleases);
				continue;
			}

			// Entries without a raster slot don't grow the storage, so they can't take the space sized for raster entries;
			// a later plan has room for them.
			const bool bIsRayTraceOnly = !bIsRasterSlot;
			const uint32 NumEntryBytes = Layout::GetNumEntryBytes(NumPoseBytes, NumPoseHalves);

			FBlock Block;
			if (!bIsDelayed && !Result.bHasMissingAllocations)
			{
				Block = bIsRayTraceOnly ? Source.AllocateCommittedBlock(NumEntryBytes, MaxCommittedEndBytes) : Source.AllocateBlock(NumEntryBytes);
			}

			if (!Block.IsValid() && bIsRayTraceOnly)
			{
				continue;
			}

			if (!Block.IsValid())
			{
				Result.bHasMissingAllocations = true;
				Result.bHasMissingRasterEntries |= bIsRasterSlot;
				continue;
			}

			ReleaseEntry(Entry, Source, OutReleases);

			Entry.Block = Block;
			Entry.NumPoseHalves = NumPoseHalves;
			++NumAllocated;
			NumAllocatedWithPreviousPose += Entry.HasPreviousPose() ? 1 : 0;
		}

		// Each failed attempt doubles the backoff; a plan without missing entries resets it.
		if (!Result.bHasMissingAllocations)
		{
			NumBackoffPlans = 0;
			NumPlansUntilAllocation = 0;
		}
		else if (!bIsDelayed)
		{
			NumBackoffPlans = FMath::Clamp(NumBackoffPlans * 2, 1u, MaxNumBackoffPlans);
			NumPlansUntilAllocation = NumBackoffPlans;
		}

		return Result;
	}
}
