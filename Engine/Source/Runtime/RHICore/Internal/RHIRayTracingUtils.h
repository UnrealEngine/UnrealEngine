// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/BitArray.h"
#include "RHICommandList.h"
#include "RHIBindingInvalidationNotifier.h"
#include "Templates/UniquePtr.h"
#include <atomic>

namespace UE::RHICore
{
	// Remembers how the persistent hit group records of one SBT were bound.
	class FPersistentSBTRecordCache final : private IRHIBindingInvalidationListener
	{
	public:
		using FGetUniformBufferNotifier = FRHIBindingInvalidationNotifier& (*)(FRHIUniformBuffer* UniformBuffer);
		using FGetGeometryNotifier = FRHIBindingInvalidationNotifier& (*)(const FRHIRayTracingGeometry* Geometry);

		RHICORE_API FPersistentSBTRecordCache(uint32 InNumRecords, FGetUniformBufferNotifier InGetUniformBufferNotifier, FGetGeometryNotifier InGetGeometryNotifier);
		UE_NONCOPYABLE(FPersistentSBTRecordCache)
		RHICORE_API ~FPersistentSBTRecordCache();

		// Call this before the parallel write. It asserts that no record appears twice, since two workers would write it at once.
		RHICORE_API void CheckRecordsUnique(TConstArrayView<FRayTracingLocalShaderBindings> Bindings);

		// Call before writing a record and skip the write on false. Safe on parallel binding workers.
		RHICORE_API bool ShouldWrite(const FRayTracingLocalShaderBindings& Binding, const FRHIRayTracingPipelineState* Pipeline);

		// Call this on the RHI timeline once the bindings are written. It remembers how persistent records were bound and forgets cleared ones.
		RHICORE_API void Update(TConstArrayView<FRayTracingLocalShaderBindings> Bindings, FRHIRayTracingPipelineState* Pipeline);

		struct FStaleBatch
		{
			FRHIRayTracingPipelineState* Pipeline = nullptr;
			TArray<FRayTracingLocalShaderBindings> Bindings; // These point into the cache and stay valid until the next Update
		};

		// Call this on the RHI timeline before the table is used. It fills OutBatches with bindings that rebind every record whose uniform buffers or geometry changed, grouped by pipeline.
		RHICORE_API void TakeStaleBindings(TArray<FStaleBatch>& OutBatches);

		bool HasStaleRecords() const { return NumStaleRecords.load(std::memory_order_acquire) != 0; }

	private:
		enum class EState : uint8
		{
			Uninitialized,
			Persistent,
			Transient,
		};

		struct FRecord
		{
			FRHIRayTracingPipelineState* Pipeline = nullptr; // Referenced while persistent
			const FRHIRayTracingGeometry* Geometry = nullptr; // Referenced while persistent
			uint8* Data = nullptr;
			uint32 SegmentIndex = 0;
			uint32 ShaderIndexInPipeline = 0;
			uint32 UserData = 0;
			uint32 WrittenVersion = 0; // Sum of the uniform buffer and geometry versions just before the RHI wrote the record
			uint16 NumUniformBuffers = 0;
			uint16 LooseParameterDataSize = 0;
			EState State = EState::Uninitialized;
			bool bOverridden = false; // A transient fallback was written over the persistent record
			uint32 OverrideVersion = 0; // Sum of the cached uniform buffer and geometry versions at that write
			uint32 GeometryListenerIndex = INDEX_NONE;

			// Data holds NumUniformBuffers uniform buffer pointers, then their listener indices, then the loose parameter data
			FRHIUniformBuffer** GetUniformBuffers() const { return reinterpret_cast<FRHIUniformBuffer**>(Data); }
			uint32* GetUniformBufferListenerIndices() const { return reinterpret_cast<uint32*>(Data + sizeof(FRHIUniformBuffer*) * NumUniformBuffers); }
			uint8* GetLooseParameterData() const { return Data + (sizeof(FRHIUniformBuffer*) + sizeof(uint32)) * NumUniformBuffers; }
			uint32& GetListenerIndex(uint32 DependencyIndex) { return DependencyIndex < NumUniformBuffers ? GetUniformBufferListenerIndices()[DependencyIndex] : GeometryListenerIndex; } // DependencyIndex NumUniformBuffers is the geometry
		};

		void Store(uint32 RecordIndex, const FRayTracingLocalShaderBindings& Binding, FRHIRayTracingPipelineState* Pipeline);
		void Reset(uint32 RecordIndex);
		void AddDependency(FRHIBindingInvalidationNotifier& Notifier, uint32 RecordIndex, uint32 DependencyIndex);
		virtual void OnBindingsInvalidated(uint64 Cookie) override;
		virtual void OnListenerIndexMoved(uint64 Cookie, uint32 NewIndex) override;
		void MarkStale(uint32 RecordIndex);
		uint32 GetDependencyVersion(const FRHIRayTracingGeometry* Geometry, TConstArrayView<FRHIUniformBuffer*> UniformBuffers) const;
		void Validate(uint32 RecordIndex, const FRayTracingLocalShaderBindings& Binding, const FRHIRayTracingPipelineState* Pipeline) const;

		TArray<FRecord> Records;
		// Listener callbacks modify the stale state and listener indices, so they're only accessed inside FRHIBindingInvalidationNotifier::GetListenerAccessScope()
		TBitArray<> StaleBits;
#if DO_CHECK
		TBitArray<> UniqueRecordBits; // Scratch for CheckRecordsUnique
#endif // DO_CHECK
		TArray<uint32> StaleRecords; // Can still list records that were reset after going stale
		std::atomic<uint32> NumStaleRecords = 0; // Mirrors StaleRecords.Num() for reads without the lock
		FGetUniformBufferNotifier GetUniformBufferNotifier;
		FGetGeometryNotifier GetGeometryNotifier;
	};

	// Tracks which slots of an SBT array changed, so each GPU buffer can be brought up to date by copying only those slots.
	class FPersistentSBTDeltaTracker
	{
	public:
		RHICORE_API explicit FPersistentSBTDeltaTracker(uint32 InNumSlots);

		// Thread safe.
		void MarkSlotChanged(uint32 Slot)
		{
			SetSlotChanged(Slot);
			const uint64 Bit = 1ull << (Slot & 63);
			if (CurrentTransient[Slot >> 6].load(std::memory_order_relaxed) & Bit)
			{
				CurrentTransient[Slot >> 6].fetch_and(~Bit, std::memory_order_relaxed);
			}
		}

		// Thread safe. Use this for slots written with memory that only lives until the next commit. If the slot isn't written again by then, Commit resets it before that memory is freed.
		void MarkSlotChangedTransient(uint32 Slot)
		{
			SetSlotChanged(Slot);
			const uint64 Bit = 1ull << (Slot & 63);
			if (!(CurrentTransient[Slot >> 6].load(std::memory_order_relaxed) & Bit))
			{
				CurrentTransient[Slot >> 6].fetch_or(Bit, std::memory_order_relaxed);
			}
		}

		// True if any slot was marked since the last Commit.
		bool HasChanges() const { return bAnyChanged.load(std::memory_order_relaxed); }

		// False if Commit would do nothing, so callers can skip it.
		bool NeedsCommit() const { return HasChanges() || bAnyPreviousTransient; }

		// Adds a GPU buffer and returns its index for Commit and InvalidateBuffer. Its first Commit copies the whole table.
		RHICORE_API uint32 AddBuffer();

		// Marks every slot of a GPU buffer out of date, so its next Commit copies the whole table. Use this when the buffer's memory was freed and recreated, since its old contents are gone.
		RHICORE_API void InvalidateBuffer(uint32 BufferIndex);

		// Call this each time the table is about to be used by the GPU, passing the GPU buffer it will read.
		// ResetSlot gets each transient slot that wasn't marked again since the previous Commit. Free their memory only after this returns.
		// CopySlot gets every slot that buffer BufferIndex is missing.
		template<typename FnResetType, typename FnCopyType>
		void Commit(uint32 BufferIndex, FnResetType&& ResetSlot, FnCopyType&& CopySlot)
		{
			bAnyPreviousTransient = false;
			for (uint32 Word = 0; Word < NumWords; ++Word)
			{
				const uint64 Expired = PreviousTransient[Word] & ~Changed[Word].load(std::memory_order_relaxed);
				for (uint64 Bits = Expired; Bits; Bits &= Bits - 1)
				{
					ResetSlot(Word * 64 + uint32(FMath::CountTrailingZeros64(Bits)));
				}

				if (Expired)
				{
					Changed[Word].fetch_or(Expired, std::memory_order_relaxed);
					bAnyChanged.store(true, std::memory_order_relaxed);
				}

				PreviousTransient[Word] = CurrentTransient[Word].exchange(0, std::memory_order_relaxed);
				bAnyPreviousTransient |= PreviousTransient[Word] != 0;
			}

			PublishChanges();
			TArray<uint64>& Dirty = BufferDirty[BufferIndex];
			for (int32 Word = 0; Word < Dirty.Num(); ++Word)
			{
				for (uint64 Bits = Dirty[Word]; Bits; Bits &= Bits - 1)
				{
					CopySlot(uint32(Word) * 64 + uint32(FMath::CountTrailingZeros64(Bits)));
				}

				Dirty[Word] = 0;
			}
		}

	private:
		void SetSlotChanged(uint32 Slot)
		{
			checkf(Slot < NumSlots, TEXT("SBT slot %u is out of range (%u slots)."), Slot, NumSlots);
			const uint64 Bit = 1ull << (Slot & 63);
			if (!(Changed[Slot >> 6].load(std::memory_order_relaxed) & Bit))
			{
				Changed[Slot >> 6].fetch_or(Bit, std::memory_order_relaxed);
			}

			if (!bAnyChanged.load(std::memory_order_relaxed))
			{
				bAnyChanged.store(true, std::memory_order_relaxed);
			}
		}

		RHICORE_API void PublishChanges();

		uint32 NumSlots;
		uint32 NumWords;
		TUniquePtr<std::atomic<uint64>[]> Changed;
		TUniquePtr<std::atomic<uint64>[]> CurrentTransient;
		TArray<uint64> PreviousTransient;
		TArray<TArray<uint64>> BufferDirty;
		std::atomic<bool> bAnyChanged = false;
		bool bAnyPreviousTransient = false; // Next Commit must reset the slots PreviousTransient lists
	};
}
