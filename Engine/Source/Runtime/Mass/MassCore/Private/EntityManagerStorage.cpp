// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Mass/EntityManagerStorage.h"
#include "Mass/EntityManagerConstants.h"
#include "Mass/EntityHandle.h"
#include "Mass/ArchetypeTypes.h"
#include "Mass/TestableEnsures.h"
#include "Templates/SharedPointer.h"
#include "Templates/MemoryOps.h"
#include "Async/UniqueLock.h"

//-----------------------------------------------------------------------------
// FConcurrentEntityStorage page publication
//
// AddPage release-stores a page pointer into its EntityPages slot; that store publishes the page. PageCount's own
// release store is sequenced after it, so there are two ways to reach a page: test the slot for null
// (TryLookupEntity, and IsValidIndex through it), or bound the index by an acquired PageCount snapshot and trust it
// (ForceRelease, Num, the destructor). LookupEntity does neither and requires its caller to have done one.
//
// Slot loads are relaxed; the dereference is ordered after its load by the address dependency, honoured in hardware
// by x86-64 and ARM. memory_order_consume names that dependency in the language, but compilers promote it to
// acquire, costing an ldar on ARMv8.0 for ordering the hardware already gives.
//
// A happens-before race detector, under USING_THREAD_SANITISER or USING_INSTRUMENTATION, sees no edge from the
// publishing store and flags the page-content reads made through a relaxed slot load. Do not answer it with
// TSAN_AFTER on the slot: that grants a full happens-before edge, stronger than the dependency it stands in for.
//-----------------------------------------------------------------------------

namespace UE::Mass
{
	//-----------------------------------------------------------------------------
	// IEntityStorageInterface
	//-----------------------------------------------------------------------------
	int32 IEntityStorageInterface::Acquire(const int32 Count, TArray<FMassEntityHandle>& OutEntityHandles)
	{
		if (Count)
		{
			const int32 StartingIndex = OutEntityHandles.Num();
			OutEntityHandles.AddZeroed(Count);
			const int32 NumberAdded = Acquire(MakeArrayView(&OutEntityHandles[StartingIndex], Count));
			if (UNLIKELY(NumberAdded < Count))
			{
				// need to remove the redundantly reserved entries
				OutEntityHandles.RemoveAt(StartingIndex + NumberAdded, Count - NumberAdded, EAllowShrinking::No);
			}
			return NumberAdded;
		}
		return 0;
	}

	//-----------------------------------------------------------------------------
	// FSingleThreadedEntityStorage
	//-----------------------------------------------------------------------------
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	void FSingleThreadedEntityStorage::Initialize(const FMassEntityManager_InitParams_SingleThreaded&)
	{
		// Index 0 is reserved so we can treat that index as an invalid entity handle
		const FMassEntityHandle SentinelEntity = AcquireOne();
		check(SentinelEntity.Index == UE::Mass::Private::InvalidEntityIndex);
	}

	FMassArchetypeData* FSingleThreadedEntityStorage::GetArchetype(int32 Index)
	{
		return Entities[Index].CurrentArchetype.Get();
	}

	const FMassArchetypeData* FSingleThreadedEntityStorage::GetArchetype(int32 Index) const
	{
		return Entities[Index].CurrentArchetype.Get();
	}

	TSharedPtr<FMassArchetypeData>& FSingleThreadedEntityStorage::GetArchetypeAsShared(int32 Index)
	{
		return Entities[Index].CurrentArchetype;
	}

	const TSharedPtr<FMassArchetypeData>& FSingleThreadedEntityStorage::GetArchetypeAsShared(int32 Index) const
	{
		return Entities[Index].CurrentArchetype;
	}

	void FSingleThreadedEntityStorage::SetArchetypeFromShared(int32 Index, TSharedPtr<FMassArchetypeData>& Archetype)
	{
		Entities[Index].CurrentArchetype = Archetype;
	}

	void FSingleThreadedEntityStorage::SetArchetypeFromShared(int32 Index, const TSharedPtr<FMassArchetypeData>& Archetype)
	{
		Entities[Index].CurrentArchetype = Archetype;
	}

	IEntityStorageInterface::EEntityState FSingleThreadedEntityStorage::GetEntityStateInternal(const FEntityData& EntityData)
	{
		if (EntityData.SerialNumber != 0)
		{
			return EntityData.CurrentArchetype.Get()
				? EEntityState::Created
				: EEntityState::Reserved;
		}

		return EEntityState::Free;
	}

	IEntityStorageInterface::EEntityState FSingleThreadedEntityStorage::GetEntityState(int32 Index) const
	{
		return GetEntityStateInternal(Entities[Index]);
	}

	int32 FSingleThreadedEntityStorage::GetSerialNumber(int32 Index) const
	{
		return Entities[Index].SerialNumber;
	}

	bool FSingleThreadedEntityStorage::IsValidIndex(int32 Index) const
	{
		return Entities.IsValidIndex(Index);
	}

	bool FSingleThreadedEntityStorage::IsValidHandle(FMassEntityHandle EntityHandle) const
	{
		return Entities.IsValidIndex(EntityHandle.Index)
			&& Entities[EntityHandle.Index].SerialNumber == EntityHandle.SerialNumber;
	}

	bool FSingleThreadedEntityStorage::IsEntityActive(FMassEntityHandle EntityHandle) const
	{
		return IsValidIndex(EntityHandle.Index)
			&& GetSerialNumber(EntityHandle.Index) == EntityHandle.SerialNumber
			&& GetEntityState(EntityHandle.Index) == UE::Mass::IEntityStorageInterface::EEntityState::Created;
	}

	FMassEntityHandle FSingleThreadedEntityStorage::GetActiveEntityHandle(int32 Index) const
	{
		if (Entities.IsValidIndex(Index))
		{
			const FEntityData& EntityData = Entities[Index];
			if (GetEntityStateInternal(EntityData) == EEntityState::Created)
			{
				return FMassEntityHandle(Index, EntityData.SerialNumber);
			}
		}
		return FMassEntityHandle();
	}

	SIZE_T FSingleThreadedEntityStorage::GetAllocatedSize() const
	{
		return Entities.GetAllocatedSize() + EntityFreeIndexList.GetAllocatedSize();
	}

#if WITH_MASSENTITY_DEBUG
	namespace Private
	{
		/** Reads the chunk size off a TChunkedArray type, which only keeps it as a template argument. */
		template<typename>
		struct TChunkedArrayBytesPerChunk;

		template<typename ElementType, uint32 BytesPerChunk, typename AllocatorType>
		struct TChunkedArrayBytesPerChunk<TChunkedArray<ElementType, BytesPerChunk, AllocatorType>>
		{
			static constexpr uint32 Value = BytesPerChunk;
		};
	} // namespace Private

	IEntityStorageInterface::FDebugMemoryStats FSingleThreadedEntityStorage::DebugGetMemoryStats() const
	{
		// Entities allocates whole chunks as it grows, so the end of the last chunk holds slots that Num doesn't count yet.
		constexpr int32 EntitiesPerChunk =
			static_cast<int32>(Private::TChunkedArrayBytesPerChunk<decltype(Entities)>::Value / sizeof(FEntityData));
		const int32 AllocatedSlotsCount = FMath::DivideAndRoundUp(Num(), EntitiesPerChunk) * EntitiesPerChunk;

		FDebugMemoryStats Stats;
		Stats.AllocatedSize = GetAllocatedSize();
		Stats.BytesPerEntity = sizeof(FEntityData);
		Stats.SlotsCount = AllocatedSlotsCount;
		Stats.FreeSlotsCount = ComputeFreeSize() + (AllocatedSlotsCount - Num());
		return Stats;
	}
#endif // WITH_MASSENTITY_DEBUG

	bool FSingleThreadedEntityStorage::IsValid(int32 Index) const
	{
		return Entities[Index].IsValid();
	}

	FMassEntityHandle FSingleThreadedEntityStorage::AcquireOne()
	{
		LLM_SCOPE_BYNAME(TEXT("Mass/SingleThreadedStorage"));
		const int32 SerialNumber = GenerateSerialNumber();
		const int32 Index = (EntityFreeIndexList.Num() > 0) ? EntityFreeIndexList.Pop(EAllowShrinking::No) : Entities.Add();
		Entities[Index].SerialNumber = SerialNumber;

		FMassEntityHandle Handle;
		Handle.SerialNumber = SerialNumber;
		Handle.Index = Index;
		return Handle;
	}

	int32 FSingleThreadedEntityStorage::Acquire(TArrayView<FMassEntityHandle> OutEntityHandles)
	{
		LLM_SCOPE_BYNAME(TEXT("Mass/SingleThreadedStorage"));
		const int32 NumToAdd = OutEntityHandles.Num();

		const int32 SerialNumber = GenerateSerialNumber();

		int32 NumAdded = 0;
		int32 CurrentEntityHandleIndex = 0;

		const int32 NumAvailableFromFreeList = FMath::Min(NumToAdd, EntityFreeIndexList.Num());
		if (NumAvailableFromFreeList > 0)
		{
			const int32 FirstIndexToUse = EntityFreeIndexList.Num() - NumAvailableFromFreeList;
			for (int32 Index = FirstIndexToUse; Index < EntityFreeIndexList.Num(); ++Index)
			{
				const int32 EntityIndex = EntityFreeIndexList[Index];
				Entities[EntityIndex].SerialNumber = SerialNumber;
				OutEntityHandles[CurrentEntityHandleIndex++] = { EntityIndex, SerialNumber };
			}
			EntityFreeIndexList.RemoveAt(FirstIndexToUse, NumAvailableFromFreeList, EAllowShrinking::No);
			NumAdded = NumAvailableFromFreeList;
		}

		if (NumAdded < NumToAdd)
		{
			const int32 RemainingCount = NumToAdd - NumAdded;
			const int32 StartingIndex = Entities.Num();
			Entities.Add(RemainingCount);
			for (int32 EntityIndex = StartingIndex; EntityIndex < Entities.Num(); ++EntityIndex)
			{
				Entities[EntityIndex].SerialNumber = SerialNumber;
				OutEntityHandles[CurrentEntityHandleIndex++] = { EntityIndex, SerialNumber };
			}
			NumAdded += RemainingCount;
		}

		return NumAdded;
	}

	int32 FSingleThreadedEntityStorage::Release(TConstArrayView<FMassEntityHandle> Handles)
	{
		LLM_SCOPE_BYNAME(TEXT("Mass/SingleThreadedStorage"));
		int DeallocateCount = 0;

		EntityFreeIndexList.Reserve(EntityFreeIndexList.Num() + Handles.Num());

		for (const FMassEntityHandle& Handle : Handles)
		{
			FEntityData& EntityData = Entities[Handle.Index];
			if (EntityData.SerialNumber == Handle.SerialNumber)
			{
				EntityData.Reset();
				EntityFreeIndexList.Add(Handle.Index);
				++DeallocateCount;
			}
		}

		return DeallocateCount;
	}

	int32 FSingleThreadedEntityStorage::ReleaseOne(FMassEntityHandle Handle)
	{
		return Release(MakeArrayView(&Handle, 1));
	}

	int32 FSingleThreadedEntityStorage::ForceRelease(TConstArrayView<FMassEntityHandle> Handles)
	{
		LLM_SCOPE_BYNAME(TEXT("Mass/SingleThreadedStorage"));
		EntityFreeIndexList.Reserve(EntityFreeIndexList.Num() + Handles.Num());
		for (const FMassEntityHandle& Handle : Handles)
		{
			FEntityData& EntityData = Entities[Handle.Index];
			EntityData.Reset();
			EntityFreeIndexList.Add(Handle.Index);
		}
		return Handles.Num();
	}

	int32 FSingleThreadedEntityStorage::ForceReleaseOne(FMassEntityHandle Handle)
	{
		return ForceRelease(MakeArrayView(&Handle, 1));
	}

	int32 FSingleThreadedEntityStorage::Num() const
	{
		return Entities.Num();
	}

	int32 FSingleThreadedEntityStorage::ComputeFreeSize() const
	{
		return EntityFreeIndexList.Num();
	}

	//-----------------------------------------------------------------------------
	// FSingleThreadedEntityStorage::FEntityData
	//-----------------------------------------------------------------------------

	FSingleThreadedEntityStorage::FEntityData::~FEntityData() = default;

	void FSingleThreadedEntityStorage::FEntityData::Reset()
	{
		CurrentArchetype.Reset();
		SerialNumber = 0;
	}

	bool FSingleThreadedEntityStorage::FEntityData::IsValid() const
	{
		return SerialNumber != 0 && CurrentArchetype.IsValid();
	}

PRAGMA_ENABLE_DEPRECATION_WARNINGS

	//-----------------------------------------------------------------------------
	// FConcurrentEntityStorage
	//-----------------------------------------------------------------------------

	void FConcurrentEntityStorage::Initialize(const FMassEntityManager_InitParams_Concurrent& InInitializationParams)
	{
		LLM_SCOPE_BYNAME(TEXT("Mass/ConcurrentStorage"));
		// Compute number of pages required
		check(FMath::IsPowerOfTwo(InInitializationParams.MaxEntitiesPerPage));
		check(FMath::IsPowerOfTwo(InInitializationParams.MaxEntityCount));
		MaxEntitiesPerPage = InInitializationParams.MaxEntitiesPerPage;
		MaxEntitiesPerPageShift = FMath::FloorLog2(InInitializationParams.MaxEntitiesPerPage);
		MaximumEntityCountShift = FMath::FloorLog2(InInitializationParams.MaxEntityCount);
		checkf(MaximumEntityCountShift < 32, TEXT("Invalid maximum entity count, cannot exceed 31 bits"));

		// Both bounds are load-bearing: AddPage rejects the final page, and page 0 spends its first index on the sentinel.
		// Stated without dividing, and ahead of the division: IsPowerOfTwo admits 0, so the divisor is still unvalidated here
		checkf(InInitializationParams.MaxEntitiesPerPage >= 2
				&& InInitializationParams.MaxEntityCount >= 2 * InInitializationParams.MaxEntitiesPerPage
			, TEXT("MaxEntitiesPerPage (%u) must be at least 2 and at most half of MaxEntityCount (%u)")
			, InInitializationParams.MaxEntitiesPerPage, InInitializationParams.MaxEntityCount);

		PagePointerCount = InInitializationParams.MaxEntityCount / InInitializationParams.MaxEntitiesPerPage;

		static_assert(std::atomic<FEntityData*>::is_always_lock_free);
		const uint64 EntityPageSize = sizeof(std::atomic<FEntityData*>) * PagePointerCount;
		EntityPages = static_cast<std::atomic<FEntityData*>*>(FMemory::Malloc(EntityPageSize, alignof(std::atomic<FEntityData*>)));
		// Constructed rather than memzeroed: std::atomic is not an implicit-lifetime type, so zeroed bytes are not a live object
		for (uint32 SlotIndex = 0; SlotIndex < PagePointerCount; ++SlotIndex)
		{
			new (EntityPages + SlotIndex) std::atomic<FEntityData*>(nullptr);
		}
	}

	FConcurrentEntityStorage::~FConcurrentEntityStorage()
	{
		if (EntityPages != nullptr)
		{
			for (uint32 Index = 0, NumPages = PageCount.load(std::memory_order_acquire); Index < NumPages; ++Index)
			{
				FEntityData* Page = EntityPages[Index].load(std::memory_order_relaxed);
				// FEntityData holds a shared archetype reference, so the slots need destructing, not just freeing.
				// Destructing the never-constructed ones is defined: AddPage memzeroes the page; DebugAssumptionsSelfTest pins zeroed-equals-default.
				DestructItems(Page, MaxEntitiesPerPage);
				FMemory::Free(Page);
				EntityPages[Index].store(nullptr, std::memory_order_relaxed);
			}
			FMemory::Free(EntityPages);
			EntityPages = nullptr;
		}
	}

	FMassArchetypeData* FConcurrentEntityStorage::GetArchetype(int32 Index)
	{
		return LookupEntity(Index).CurrentArchetype.Get();
	}

	const FMassArchetypeData* FConcurrentEntityStorage::GetArchetype(int32 Index) const
	{
		return LookupEntity(Index).CurrentArchetype.Get();
	}

	TSharedPtr<FMassArchetypeData>& FConcurrentEntityStorage::GetArchetypeAsShared(int32 Index)
	{
		return LookupEntity(Index).CurrentArchetype;
	}

	const TSharedPtr<FMassArchetypeData>& FConcurrentEntityStorage::GetArchetypeAsShared(int32 Index) const
	{
		return LookupEntity(Index).CurrentArchetype;
	}

	void FConcurrentEntityStorage::SetArchetypeFromShared(int32 Index, TSharedPtr<FMassArchetypeData>& Archetype)
	{
		LookupEntity(Index).CurrentArchetype = Archetype;
	}

	void FConcurrentEntityStorage::SetArchetypeFromShared(int32 Index, const TSharedPtr<FMassArchetypeData>& Archetype)
	{
		LookupEntity(Index).CurrentArchetype = Archetype;
	}

	IEntityStorageInterface::EEntityState FConcurrentEntityStorage::GetEntityStateInternal(const FEntityData& EntityData) const
	{
		//
		// || Archetype || IsAllocated  || Result    |
		//  |  nullptr   |      0       |  Free     |
		//  |  nullptr   |      1       |  Reserved |
		//  | !nullptr   |      1       |  Created  |
		//
		if (EntityData.CurrentArchetype != nullptr)
		{
			return EEntityState::Created;
		}

		return EntityData.IsAllocated()
			? EEntityState::Reserved
			: EEntityState::Free;
	}

	IEntityStorageInterface::EEntityState FConcurrentEntityStorage::GetEntityState(int32 Index) const
	{
		return GetEntityStateInternal(LookupEntity(Index));
	}

	int32 FConcurrentEntityStorage::GetSerialNumber(int32 Index) const
	{
		return LookupEntity(Index).GetSerialNumber();
	}

	bool FConcurrentEntityStorage::IsValidIndex(int32 Index) const
	{
		return TryLookupEntity(Index) != nullptr;
	}

#if WITH_MASSENTITY_DEBUG
	namespace Private
	{
		// one function per caller, so that each caller keeps its own ensure site
		// each is out of line and takes the handle by value, so that the callers keep nothing of the report on their stack
		UE_COLD static void ReportInvalidHandleMatchingUnallocatedSlot(const FMassEntityHandle EntityHandle)
		{
			testableEnsureMsgf(false
				, "UE::Mass::FConcurrentEntityStorage::IsValidHandle: handle {%d, %d} matches the generation of a slot that is not allocated."
				" The storage never issued this handle,"
				" the slot's generation wrapped, or the slot is on the free list twice and an acquire of it raced a release."
				" Concurrent releases of one handle put a slot there twice. All are outside the storage's contract,"
				" and the handle is reported invalid."
				, EntityHandle.Index, EntityHandle.SerialNumber);
		}

		UE_COLD static void ReportSkippedHandleMatchingUnallocatedSlot(const FMassEntityHandle EntityHandle)
		{
			testableEnsureMsgf(false
				, "UE::Mass::FConcurrentEntityStorage::Release: handle {%d, %d} matches the generation of a slot that is not allocated."
				" The storage never issued this handle,"
				" the slot's generation wrapped, or the slot is on the free list twice and an acquire of it raced a release."
				" Concurrent releases of one handle put a slot there twice. All are outside the storage's contract,"
				" and the handle is skipped."
				, EntityHandle.Index, EntityHandle.SerialNumber);
		}
	} // namespace Private
#endif // WITH_MASSENTITY_DEBUG

	bool FConcurrentEntityStorage::IsValidHandle(FMassEntityHandle EntityHandle) const
	{
		const FEntityData* EntityData = TryLookupEntity(EntityHandle.Index);
		// both fields come from one read of State, so a racing release of this handle cannot pair its old serial number with the cleared flag
		// State is a plain uint32, so the single read is what compilers emit, not a language guarantee
		const uint32 State = EntityData != nullptr ? EntityData->State : 0;
		const bool bIsAllocated = FEntityData::IsAllocated(State);
		const bool bSerialNumberMatches = EntityData != nullptr && FEntityData::GetSerialNumber(State) == EntityHandle.SerialNumber;
#if WITH_MASSENTITY_DEBUG
		if (UNLIKELY(bSerialNumberMatches && bIsAllocated == false))
		{
			Private::ReportInvalidHandleMatchingUnallocatedSlot(EntityHandle);
		}
#endif // WITH_MASSENTITY_DEBUG
		return bSerialNumberMatches && bIsAllocated;
	}

	bool FConcurrentEntityStorage::IsEntityActive(FMassEntityHandle EntityHandle) const
	{
		const FEntityData* EntityData = TryLookupEntity(EntityHandle.Index);
		return EntityData != nullptr
			&& EntityData->GetSerialNumber() == EntityHandle.SerialNumber
			&& GetEntityStateInternal(*EntityData) == UE::Mass::IEntityStorageInterface::EEntityState::Created;
	}

	FMassEntityHandle FConcurrentEntityStorage::GetActiveEntityHandle(int32 Index) const
	{
		const FEntityData* EntityData = TryLookupEntity(Index);
		if (EntityData == nullptr || EntityData->CurrentArchetype == nullptr)
		{
			return FMassEntityHandle();
		}
		// both fields come from one read of State, so a racing release cannot yield the generation it leaves in the free slot
		const uint32 State = EntityData->State;
		return FEntityData::IsAllocated(State)
			? FMassEntityHandle(Index, FEntityData::GetSerialNumber(State))
			: FMassEntityHandle();
	}

	SIZE_T FConcurrentEntityStorage::GetAllocatedSize() const
	{
		const SIZE_T EntityFreeListSizeBytes = EntityFreeIndexList.GetAllocatedSize();

		// Allocated size to pages
		const SIZE_T PageSizeBytes = ComputePageSize();
		const SIZE_T PageAllocatedSizeBytes = PageCount.load(std::memory_order_relaxed) * PageSizeBytes;

		// Size of page pointer array
		const SIZE_T PagePointerArraySizeBytes = PagePointerCount * sizeof(std::atomic<FEntityData*>);

		return PageAllocatedSizeBytes + PagePointerArraySizeBytes + EntityFreeListSizeBytes;
	}

#if WITH_MASSENTITY_DEBUG
	IEntityStorageInterface::FDebugMemoryStats FConcurrentEntityStorage::DebugGetMemoryStats() const
	{
		// AddPage runs under this lock, so the page count and the free list can't change between the reads.
		UE::TUniqueLock FreeListLock(FreeListMutex);
		FDebugMemoryStats Stats;
		Stats.AllocatedSize = GetAllocatedSize();
		Stats.BytesPerEntity = sizeof(FEntityData);
		Stats.SlotsCount = Num();
		Stats.FreeSlotsCount = ComputeFreeSize();
		return Stats;
	}
#endif // WITH_MASSENTITY_DEBUG

	bool FConcurrentEntityStorage::IsValid(int32 Index) const
	{
		return LookupEntity(Index).CurrentArchetype != nullptr;
	}

	bool FConcurrentEntityStorage::AddPage()
	{
		LLM_SCOPE_BYNAME(TEXT("Mass/ConcurrentStorage"));
		check(FreeListMutex.IsLocked());
		UE::TUniqueLock PageAllocateLock(PageAllocateMutex);

		// Allocate new page
		const uint32 NewPageIndex = PageCount.load(std::memory_order_relaxed);
		// One page stricter than the EntityPages bound: the final page is rejected, so its pointer slot is never used.
		if (!testableEnsureMsgf(((NewPageIndex + 1) << MaxEntitiesPerPageShift) < (1u << MaximumEntityCountShift)
			, "Exhausted number of entities"))
		{
			return false;
		}

		const uint64 PageSize = ComputePageSize();
		FEntityData* Page = static_cast<FEntityData*>(FMemory::Malloc(PageSize, alignof(FEntityData)));

		if (Page == nullptr)
		{
			return false;
		}

		/*for (int32 Index = 0, End = MaxEntitiesPerPage; Index < End; ++Index)
		{
			new (Page + Index) FEntityData();
		}*/
		FMemory::Memzero(Page, PageSize);

		// Somewhat tricksy thing here to be aware of
		// MassEntityManager expects the very first allocated entity to be at index 0
		static_assert(UE::Mass::Private::InvalidEntityIndex == 0, "Free Entity list algorithm depends on InvalidEntityIndex being 0");
		int32 NewEntityIndexStart;
		if (LIKELY(NewPageIndex != 0))
		{
			NewEntityIndexStart = NewPageIndex << MaxEntitiesPerPageShift;
		}
		else
		{
			NewEntityIndexStart = 1;
			// Allocate the 0th entity. It will always be the sentinel entity that InvalidEntityIndex points to.
			// Constructed before the page is published below, so a reader that reaches this page also sees the sentinel
			FEntityData* SentinelEntity = new (Page + UE::Mass::Private::InvalidEntityIndex) FEntityData();
			SentinelEntity->MarkAcquired();
		}

		EntityPages[NewPageIndex].store(Page, std::memory_order_release);
		// Sequenced after the slot store, so an acquire load of the count also publishes every counted slot
		PageCount.store(NewPageIndex + 1, std::memory_order_release);

		const int32 NewEntityIndexEnd = (NewPageIndex + 1) << MaxEntitiesPerPageShift;

		EntityFreeIndexList.Reserve(NewEntityIndexEnd - NewEntityIndexStart);

		// Push free entities indices onto the stack backwards so new entities pop off in order
		for (int32 NewEntityIndex = NewEntityIndexEnd - 1; NewEntityIndex >= NewEntityIndexStart; --NewEntityIndex)
		{
			// Setup the free list
			EntityFreeIndexList.Push(NewEntityIndex);
		}

		return true;
	}

	FMassEntityHandle FConcurrentEntityStorage::AcquireOne()
	{
		int32 EntityIndex;
		{
			UE::TUniqueLock FreeListLock(FreeListMutex);

			if (UNLIKELY(EntityFreeIndexList.IsEmpty()))
			{
				if (UNLIKELY(AddPage() == false))
				{
					// Free list is still empty. Report the failure the same way the batch Acquire does.
					return FMassEntityHandle();
				}
			}

			EntityIndex = EntityFreeIndexList.Pop(EAllowShrinking::No);

			++EntityCount;
		}

		FEntityData& EntityData = LookupEntity(EntityIndex);
		// marks the slot allocated and advances its generation
		// an issued serial number is thus neither 0, which FMassEntityHandle::IsSet treats as unset, nor the generation the last release left
		EntityData.MarkAcquired();
		int32 SerialNumber = EntityData.GetSerialNumber();

		FMassEntityHandle Handle;
		Handle.SerialNumber = SerialNumber;
		Handle.Index = EntityIndex;
		return Handle;
	}

	int32 FConcurrentEntityStorage::Acquire(TArrayView<FMassEntityHandle> OutEntityHandles)
	{
		const int32 NumberToAdd = OutEntityHandles.Num();

		int32 CountAdded = 0;
		int32 CountLeft = NumberToAdd;
		int32 CurrentEntityHandleIndex = 0;

		while (CountLeft > 0)
		{
			UE::TUniqueLock FreeListLock(FreeListMutex);

			if (UNLIKELY(EntityFreeIndexList.IsEmpty()))
			{
				if (AddPage() == false)
				{
					break;
				}
			}

			const int32 CountToProcess = FMath::Min(CountLeft, EntityFreeIndexList.Num());

			for (int32 Iteration = 0; Iteration < CountToProcess; ++Iteration)
			{
				const int32 EntityIndex = EntityFreeIndexList.Pop(EAllowShrinking::No);

				FEntityData& EntityData = LookupEntity(EntityIndex);
				// marks the slot allocated and advances its generation
				// an issued serial number is thus neither 0, which FMassEntityHandle::IsSet treats as unset, nor the generation the last release left
				EntityData.MarkAcquired();
				const int32 SerialNumber = EntityData.GetSerialNumber();

				OutEntityHandles[CurrentEntityHandleIndex++] = { EntityIndex, SerialNumber };
			}

			CountAdded += CountToProcess;
			EntityCount += CountToProcess;
			CountLeft -= CountToProcess;
		}

		return CountAdded;
	}

	int32 FConcurrentEntityStorage::Release(TConstArrayView<FMassEntityHandle> Handles)
	{
		LLM_SCOPE_BYNAME(TEXT("Mass/ConcurrentStorage"));
		int32 DeallocateCount = 0;

		int32 BeginHandlesIndexToFree = 0;
		int32 AllocatedRunLength = 0;

		// Helper to add a range of handles to the EntityFreeIndexList
		auto FreeRunOfHandles = [this, &BeginHandlesIndexToFree, &AllocatedRunLength, Handles]()
		{
			if (AllocatedRunLength > 0) // Cheaper than taking the lock for each in case of runs of unallocated handles
			{
				UE::TUniqueLock FreeListLock(FreeListMutex);
				EntityFreeIndexList.Reserve(EntityFreeIndexList.Num() + AllocatedRunLength);
				for (int32 IndexToFree = BeginHandlesIndexToFree; IndexToFree < BeginHandlesIndexToFree + AllocatedRunLength; ++IndexToFree)
				{
					const FMassEntityHandle& HandleToFree = Handles[IndexToFree];
					EntityFreeIndexList.Add(HandleToFree.Index);
				}
			}
			BeginHandlesIndexToFree += (AllocatedRunLength + 1); // +1 to skip to next iteration
			AllocatedRunLength = 0;
		};

		for (int32 Index = 0, End = Handles.Num(); Index < End; ++Index)
		{
			const FMassEntityHandle& Handle = Handles[Index];
			// A stale handle can name an index in a page that was never allocated, so the index is validated before it is dereferenced
			FEntityData* EntityData = TryLookupEntity(Handle.Index);
			const uint32 State = EntityData != nullptr ? EntityData->State : 0;
			const bool bIsAllocated = FEntityData::IsAllocated(State);
			const bool bSerialNumberMatches = EntityData != nullptr && FEntityData::GetSerialNumber(State) == Handle.SerialNumber;
#if WITH_MASSENTITY_DEBUG
			if (UNLIKELY(bSerialNumberMatches && bIsAllocated == false))
			{
				Private::ReportSkippedHandleMatchingUnallocatedSlot(Handle);
			}
#endif // WITH_MASSENTITY_DEBUG
			if (bSerialNumberMatches && bIsAllocated)
			{
				++AllocatedRunLength;

				EntityData->MarkReleasedFrom(State);
				EntityData->CurrentArchetype.Reset();

				++DeallocateCount;
			}
			else
			{
				// Skip, this one isn't allocated
				// Return the last run to the free list
				// Ideally this code never runs but we cannot control what is passed into the Release() function
				FreeRunOfHandles();
			}
		}

		// Free any remaining handles
		FreeRunOfHandles();

		{
			UE::TUniqueLock FreeListLock(FreeListMutex);
			EntityCount -= DeallocateCount;
		}

		return DeallocateCount;
	}

	int32 FConcurrentEntityStorage::ReleaseOne(FMassEntityHandle Handle)
	{
		return Release(MakeArrayView(&Handle, 1));
	}

	int32 FConcurrentEntityStorage::ForceRelease(TConstArrayView<FMassEntityHandle> Handles)
	{
		LLM_SCOPE_BYNAME(TEXT("Mass/ConcurrentStorage"));
		// the serial number of a handle is not checked, so every in-range allocated slot named is released
		// an out-of-range index and a slot that is not allocated are skipped and reported
		int32 DeallocateCount = 0;
		int32 RejectedCount = 0;
		int32 FirstRejectedIndex = INDEX_NONE;
		// positions in Handles the first loop skipped, ascending, so the free list loop skips the same ones
		TArray<int32, TInlineAllocator<8>> SkippedHandlePositions;

		// The acquire pairs with the PageCount release store in AddPage, publishing every counted slot to the LookupEntity calls below
		const uint32 PageCountSnapshot = PageCount.load(std::memory_order_acquire);
		auto IsIndexInSnapshot = [this, PageCountSnapshot](const int32 Index)
		{
			return Index >= 0 && (static_cast<uint32>(Index) >> MaxEntitiesPerPageShift) < PageCountSnapshot;
		};

		for (int32 HandlePosition = 0; HandlePosition < Handles.Num(); ++HandlePosition)
		{
			const FMassEntityHandle& Handle = Handles[HandlePosition];
			if (IsIndexInSnapshot(Handle.Index) == false)
			{
				FirstRejectedIndex = RejectedCount == 0 ? Handle.Index : FirstRejectedIndex;
				++RejectedCount;
				SkippedHandlePositions.Add(HandlePosition);
				continue;
			}
			FEntityData& EntityData = LookupEntity(Handle.Index);
			const uint32 State = EntityData.State;
			const bool bIsAllocated = FEntityData::IsAllocated(State);
			if (bIsAllocated == false)
			{
				testableEnsureMsgf(false
					, "%hs: slot %d is not allocated. ForceRelease callers guarantee every handle names an allocated slot,"
					" and the slot is skipped."
					, __FUNCTION__, Handle.Index);
				// releasing a free slot would put it on the free list twice
				SkippedHandlePositions.Add(HandlePosition);
				continue;
			}

			EntityData.MarkReleasedFrom(State);
			EntityData.CurrentArchetype.Reset();
			++DeallocateCount;
		}

		testableEnsureMsgf(RejectedCount == 0
			, "Skipped %d out-of-range entity indices, first %d; ForceRelease callers guarantee every handle is allocated"
			, RejectedCount, FirstRejectedIndex);

		{
			UE::TUniqueLock FreeListLock(FreeListMutex);
			EntityFreeIndexList.Reserve(EntityFreeIndexList.Num() + DeallocateCount);
			int32 NextSkipped = 0;
			for (int32 HandlePosition = 0; HandlePosition < Handles.Num(); ++HandlePosition)
			{
				if (NextSkipped < SkippedHandlePositions.Num() && SkippedHandlePositions[NextSkipped] == HandlePosition)
				{
					++NextSkipped;
					continue;
				}
				EntityFreeIndexList.Add(Handles[HandlePosition].Index);
			}

			EntityCount -= DeallocateCount;
		}

		return DeallocateCount;
	}

	int32 FConcurrentEntityStorage::ForceReleaseOne(FMassEntityHandle Handle)
	{
		return ForceRelease(MakeArrayView(&Handle, 1));
	}

	int32 FConcurrentEntityStorage::Num() const
	{
		// Acquire, not relaxed: debug callers bound a loop by this and then reach pages via LookupEntity without a slot check
		// The count is what publishes those slots to them
		return MaxEntitiesPerPage * PageCount.load(std::memory_order_acquire);
	}

	int32 FConcurrentEntityStorage::ComputeFreeSize() const
	{
		return EntityFreeIndexList.Num();
	}

	FConcurrentEntityStorage::FEntityData& FConcurrentEntityStorage::LookupEntity(int32 Index)
	{
		// PageIndex is which Page in the array of pages we need to access
		const uint32 PageIndex = static_cast<uint32>(Index) >> MaxEntitiesPerPageShift;

		// Convert the entity index into the index with respect to the page
		const uint32 EntityOffset = (PageIndex << MaxEntitiesPerPageShift);
		const uint32 InternalPageIndex = static_cast<uint32>(Index) - EntityOffset;

		check((Index >= 0) && (Index >= static_cast<int32>(EntityOffset))); // Check against negative values;

		// Pointer to start of page. The caller has established that the page is published, through TryLookupEntity,
		// an acquired PageCount snapshot, or a lock
		FEntityData* PageStart = EntityPages[PageIndex].load(std::memory_order_relaxed);
		FEntityData& EntityData = PageStart[InternalPageIndex];
		return EntityData;
	}

	const FConcurrentEntityStorage::FEntityData& FConcurrentEntityStorage::LookupEntity(int32 Index) const
	{
		return const_cast<FConcurrentEntityStorage*>(this)->LookupEntity(Index);
	}

	FConcurrentEntityStorage::FEntityData* FConcurrentEntityStorage::TryLookupEntity(int32 Index)
	{
		if (UNLIKELY(Index < 0))
		{
			return nullptr;
		}

		// Bounded by the EntityPages length rather than by PageCount: the slot, not the count, says whether the page exists
		const uint32 PageIndex = static_cast<uint32>(Index) >> MaxEntitiesPerPageShift;
		if (UNLIKELY(PageIndex >= PagePointerCount))
		{
			return nullptr;
		}

		const uint32 InternalPageIndex = static_cast<uint32>(Index) - (PageIndex << MaxEntitiesPerPageShift);

		// One load serves as both the publication test and the page pointer
		FEntityData* PageStart = EntityPages[PageIndex].load(std::memory_order_relaxed);
		return PageStart != nullptr ? PageStart + InternalPageIndex : nullptr;
	}

	const FConcurrentEntityStorage::FEntityData* FConcurrentEntityStorage::TryLookupEntity(int32 Index) const
	{
		return const_cast<FConcurrentEntityStorage*>(this)->TryLookupEntity(Index);
	}

	uint64 FConcurrentEntityStorage::ComputePageSize() const
	{
		return sizeof(FEntityData) << MaxEntitiesPerPageShift;
	}

#if WITH_MASSENTITY_DEBUG
	bool FConcurrentEntityStorage::DebugAssumptionsSelfTest()
	{
		// future proofing in case FEntityData's or TSharedPtr's internals change and make MemZero-ing not produce
		// the same results as default FEntityData's constructor
		FEntityData DefaultData;
		FEntityData ZeroedData;
		FMemory::Memzero(&ZeroedData, sizeof(FEntityData));

		if (DefaultData != ZeroedData)
		{
			UE_LOGF(LogMass, Error, "%s assumption about default FEntityData values is no longer true.", __FUNCTION__);
			return false;
		}

		return true;
	}
#endif // WITH_MASSENTITY_DEBUG

	//-----------------------------------------------------------------------------
	// FConcurrentEntityStorage::FEntityData
	//-----------------------------------------------------------------------------
	FConcurrentEntityStorage::FEntityData::~FEntityData() = default;

	int32 FConcurrentEntityStorage::FEntityData::GetSerialNumber() const
	{
		return GetSerialNumber(State);
	}

	void FConcurrentEntityStorage::FEntityData::MarkAcquired()
	{
		static_assert(ComputeNextState(0, /*bAllocated=*/true) == (1 | AllocatedBit), "The first acquire of a slot yields generation 1");
		static_assert(ComputeNextState(1 | AllocatedBit, /*bAllocated=*/false) == 2, "A release advances the generation and clears the flag");
		static_assert(ComputeNextState(GenerationMask | AllocatedBit, /*bAllocated=*/false) == 1, "A generation wrapping on a release skips 0");
		static_assert(ComputeNextState(GenerationMask, /*bAllocated=*/true) == (1 | AllocatedBit), "A generation wrapping on an acquire skips 0");
		static_assert(MaxGenerationBits < 32, "AllocatedBit has to fit in State");
		State = ComputeNextState(State, /*bAllocated=*/true);
	}

	void FConcurrentEntityStorage::FEntityData::MarkReleasedFrom(const uint32 InState)
	{
		State = ComputeNextState(InState, /*bAllocated=*/false);
	}

	bool FConcurrentEntityStorage::FEntityData::operator==(const FEntityData& Other) const
	{
		return CurrentArchetype == Other.CurrentArchetype
			&& State == Other.State;
	}
} // namespace UE::Mass
