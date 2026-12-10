// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Async/TransactionallySafeMutex.h"
#include "Containers/ChunkedArray.h"
#include "Misc/TVariant.h"
#include "Templates/SharedPointer.h"
#include "Mass/ProcessingTypes.h"
#include <atomic>

#define UE_API MASSCORE_API

struct FMassArchetypeData;
struct FMassEntityHandle;

/**
 * Initialization parameters to configure MassEntityManager to reserve entities only single threaded
 * Supported in all build configurations
 */
struct
	UE_DEPRECATED(5.8, "Single threaded entity storage is being removed. Use FMassEntityManager_InitParams_Concurrent instead.")
	FMassEntityManager_InitParams_SingleThreaded {};

/**
 * Initialization parameters to configure MassEntityManager to concurrently reserve entities
 * Only supported in editor builds.
 *
 * Expected static memory requirement for array of Page pointers can be computed:
 * MaxPages = MaxEntityCount / MaxEntitiesPerPage
 * MemorySize = MaxPages * sizeof(std::atomic<Page*>)
 *
 * For default values, expectation is 128kB
 */
struct FMassEntityManager_InitParams_Concurrent
{
	/**
	 * Maximum supported entities by the MassEntityManager
	 * Must be multiple of 2
	 */
	uint32 MaxEntityCount = 1 << 30; // 1 billion

	/**
	 * Number of entities per chunk
	 * Must be multiple of 2
	 */
	uint32 MaxEntitiesPerPage = 1 << 16; // 65536
};

PRAGMA_DISABLE_DEPRECATION_WARNINGS
using FMassEntityManagerStorageInitParams = TVariant<FMassEntityManager_InitParams_SingleThreaded, FMassEntityManager_InitParams_Concurrent>;
PRAGMA_ENABLE_DEPRECATION_WARNINGS

namespace UE::Mass
{
	/**
	 * Interface that abstracts the storage system for Mass Entities in the EntityManager
	 * This may be temporary until the concurrent mechanism has been vetted for performance
	 */
	class IEntityStorageInterface
	{
	public:
		enum class EEntityState
		{
			/** Entity index refers to an entity that is free to be reserved or created */
			Free,
			/** Entity index refers to a reserved entity */
			Reserved,
			/** Entity index refers to an entity assigned to an archetype */
			Created
		};
		virtual ~IEntityStorageInterface() = default;

		virtual FMassArchetypeData* GetArchetype(int32 Index) = 0;
		virtual const FMassArchetypeData* GetArchetype(int32 Index) const = 0;
		virtual TSharedPtr<FMassArchetypeData>& GetArchetypeAsShared(int32 Index) = 0;
		virtual const TSharedPtr<FMassArchetypeData>& GetArchetypeAsShared(int32 Index) const = 0;

		virtual void SetArchetypeFromShared(int32 Index, TSharedPtr<FMassArchetypeData>& Archetype) = 0;
		virtual void SetArchetypeFromShared(int32 Index, const TSharedPtr<FMassArchetypeData>& Archetype) = 0;

		/**
		 * Returns true if the given entity at index is currently reserved
		 * False if free or assigned an archetype
		 */
		virtual EEntityState GetEntityState(int32 Index) const = 0;

		virtual int32 GetSerialNumber(int32 Index) const = 0;

		/** Checks if index can be used to access entity data */
		virtual bool IsValidIndex(int32 Index) const = 0;

		/**
		 * Checks if the given handle is valid in the context od this storage, i.e. whether the
		 * index is valid and the serial number associated with it matches the handle's.
		 * FConcurrentEntityStorage also requires the entry to be allocated.
		 */
		virtual bool IsValidHandle(FMassEntityHandle EntityHandle) const = 0;

		virtual bool IsEntityActive(FMassEntityHandle EntityHandle) const = 0;

		/**
		 * Builds an up-to-date handle for the entity at the given index.
		 * @return a handle naming the entity when the index is valid and the entity is in the Created state, an unset handle otherwise.
		 */
		virtual FMassEntityHandle GetActiveEntityHandle(int32 Index) const = 0;

		virtual SIZE_T GetAllocatedSize() const = 0;

#if WITH_MASSENTITY_DEBUG
		struct FDebugMemoryStats
		{
			/** Same as GetAllocatedSize. */
			SIZE_T AllocatedSize = 0;
			/** Size in bytes of the data kept for every entity slot, whether the slot is in use or free. */
			SIZE_T BytesPerEntity = 0;
			/**
			 * Number of entity slots the storage holds memory for, whether in use or free. This is Num plus any slots allocated
			 * ahead of time that Num doesn't count.
			 */
			int32 SlotsCount = 0;
			/** Subset of SlotsCount that isn't in use. This is ComputeFreeSize plus the same slots allocated ahead of time. */
			int32 FreeSlotsCount = 0;
		};
		/** Reads the memory held by the storage in one go, so the figures agree with each other. */
		virtual FDebugMemoryStats DebugGetMemoryStats() const = 0;
#endif // WITH_MASSENTITY_DEBUG

		/** Checks if entity at Index is built */
		virtual bool IsValid(int32 Index) const = 0;

		/**
		 * Produce a single entity handle.
		 * @return the new handle, or an unset handle if the storage could not grow. Acquire reports the same
		 *	condition by returning fewer entities than requested.
		 * @note an unset handle addresses index 0, the reserved sentinel slot.
		 */
		virtual FMassEntityHandle AcquireOne() = 0;

		/**
		 * @return number of entities actually added
		 */
		int32 Acquire(const int32 Count, TArray<FMassEntityHandle>& OutEntityHandles);
		virtual int32 Acquire(TArrayView<FMassEntityHandle> OutEntityHandles) = 0;

		virtual int32 Release(TConstArrayView<FMassEntityHandle> Handles) = 0;
		virtual int32 ReleaseOne(FMassEntityHandle Handles) = 0;

		/**
		 * Bypasses Serial Number Check
		 * Only use if caller has ensured serial number matches or for debug purposes
		 */
		virtual int32 ForceRelease(TConstArrayView<FMassEntityHandle> Handles) = 0;
		virtual int32 ForceReleaseOne(FMassEntityHandle Handle) = 0;

		/**
		 * Returns the number of entity slots, whether in use or free, including the slot reserved for the invalid entity index.
		 * For debug purposes only. In multi-threaded environments, the result is going to be out of date
		 */
		virtual int32 Num() const = 0;

		/**
		 * Returns the number of entities that are free
		 * For debug purposes only. In multi-threaded environments, the result is going to be out of date
		 */
		virtual int32 ComputeFreeSize() const = 0;
	};

	//-----------------------------------------------------------------------------
	// FSingleThreadedEntityStorage
	//-----------------------------------------------------------------------------
	/**
	 * This storage backend should be used when the user of MassEntityManager can guarantee
	 * that all entity management will be done on a single thread.
	 */
	class
		UE_DEPRECATED(5.8, "Single threaded entity storage is being removed. Use FConcurrentEntityStorage instead.")
		FSingleThreadedEntityStorage final : public IEntityStorageInterface
	{
	public:
PRAGMA_DISABLE_DEPRECATION_WARNINGS
		void Initialize(const FMassEntityManager_InitParams_SingleThreaded&);
PRAGMA_ENABLE_DEPRECATION_WARNINGS
		virtual FMassArchetypeData* GetArchetype(int32 Index) override;
		virtual const FMassArchetypeData* GetArchetype(int32 Index) const override;
		virtual TSharedPtr<FMassArchetypeData>& GetArchetypeAsShared(int32 Index) override;
		virtual const TSharedPtr<FMassArchetypeData>& GetArchetypeAsShared(int32 Index) const override;
		virtual void SetArchetypeFromShared(int32 Index, TSharedPtr<FMassArchetypeData>&) override;
		virtual void SetArchetypeFromShared(int32 Index, const TSharedPtr<FMassArchetypeData>&) override;
		virtual EEntityState GetEntityState(int32 Index) const override;
		virtual int32 GetSerialNumber(int32 Index) const override;
		virtual bool IsValidIndex(int32 Index) const override;
		virtual bool IsValidHandle(FMassEntityHandle EntityHandle) const override;
		virtual bool IsEntityActive(FMassEntityHandle EntityHandle) const override;
		virtual FMassEntityHandle GetActiveEntityHandle(int32 Index) const override;
		virtual SIZE_T GetAllocatedSize() const override;
#if WITH_MASSENTITY_DEBUG
		virtual FDebugMemoryStats DebugGetMemoryStats() const override;
#endif // WITH_MASSENTITY_DEBUG
		virtual bool IsValid(int32 Index) const override;
		virtual FMassEntityHandle AcquireOne() override;
		using IEntityStorageInterface::Acquire;
		virtual int32 Acquire(TArrayView<FMassEntityHandle> OutEntityHandles) override;
		virtual int32 Release(TConstArrayView<FMassEntityHandle> Handles) override;
		virtual int32 ReleaseOne(FMassEntityHandle Handle) override;
		virtual int32 ForceRelease(TConstArrayView<FMassEntityHandle> Handles) override;
		virtual int32 ForceReleaseOne(FMassEntityHandle Handle) override;
		virtual int32 Num() const override;
		virtual int32 ComputeFreeSize() const override;

	private:
		struct FEntityData
		{
			TSharedPtr<FMassArchetypeData> CurrentArchetype;
			int32 SerialNumber = 0;

			~FEntityData();
			void Reset();
			bool IsValid() const;
		};

		static EEntityState GetEntityStateInternal(const FEntityData& EntityData);

		std::atomic<int32> NextSerialNumber = 0;

		AUTORTFM_OPEN
		int32 GenerateSerialNumber()
		{
			// The serial number only needs to be unique; it doesn't need to be rolled back if an AutoRTFM transaction fails.
			return NextSerialNumber.fetch_add(1);
		}

		TChunkedArray<FEntityData> Entities;
		TArray<int32> EntityFreeIndexList;
	};

	//-----------------------------------------------------------------------------
	// FConcurrentEntityStorage
	//-----------------------------------------------------------------------------
	/**
	 * This storage backend allows for entities to be concurrently reserved. Reserved entities can also
	 * be concurrently freed.
	 * Creation of entities (i.e. assignment of an archetype and addition of data into chunks) cannot be done
	 * concurrently with this implementation.
	 *
	 * IsValidHandle, Release and ReleaseOne accept a handle if and only if its serial number equals that of an allocated slot.
	 * - A handle issued earlier and since released is rejected.
	 * - A forged handle carrying the serial number of a free slot is rejected.
	 *   Examples are {Index, 0} for a slot that was never acquired, and the current generation of a released slot.
	 * - A forged handle carrying the serial number of an allocated slot is accepted as the handle issued for that slot.
	 *
	 * Caller contract:
	 * - ForceRelease and ForceReleaseOne name allocated slots only.
	 *   They use the index of a handle alone: FMassEntityManager::BatchDestroyEntityChunks passes handles that carry no serial number.
	 *   A slot that is not allocated is skipped in every build configuration, as is an out-of-range index, and reported where DO_ENSURE is on.
	 * - Concurrent calls to Release, ReleaseOne, ForceRelease and ForceReleaseOne never name the same slot.
	 *   The slot is updated outside FreeListMutex, so two concurrent releases of one handle can both succeed.
	 * - A handle is not used once the generation of its slot has wrapped, a known limit described at FEntityData::State.
	 * With WITH_MASSENTITY_DEBUG and DO_ENSURE, IsValidHandle and Release report a handle carrying the serial number of a slot that is not allocated.
	 */
	class FConcurrentEntityStorage final : public IEntityStorageInterface
	{
	public:

		void Initialize(const FMassEntityManager_InitParams_Concurrent& InInitializationParams);

		virtual ~FConcurrentEntityStorage() override;

		virtual FMassArchetypeData* GetArchetype(int32 Index) override;
		virtual const FMassArchetypeData* GetArchetype(int32 Index) const override;
		virtual TSharedPtr<FMassArchetypeData>& GetArchetypeAsShared(int32 Index) override;
		virtual const TSharedPtr<FMassArchetypeData>& GetArchetypeAsShared(int32 Index) const override;
		virtual void SetArchetypeFromShared(int32 Index, TSharedPtr<FMassArchetypeData>& Archetype) override;
		virtual void SetArchetypeFromShared(int32 Index, const TSharedPtr<FMassArchetypeData>& Archetype) override;
		virtual EEntityState GetEntityState(int32 Index) const override;
		virtual int32 GetSerialNumber(int32 Index) const override;
		virtual bool IsValidIndex(int32 Index) const override;
		virtual bool IsValidHandle(FMassEntityHandle EntityHandle) const override;
		virtual bool IsEntityActive(FMassEntityHandle EntityHandle) const override;
		virtual FMassEntityHandle GetActiveEntityHandle(int32 Index) const override;
		virtual SIZE_T GetAllocatedSize() const override;
#if WITH_MASSENTITY_DEBUG
		virtual FDebugMemoryStats DebugGetMemoryStats() const override;
#endif // WITH_MASSENTITY_DEBUG
		virtual bool IsValid(int32 Index) const override;
		virtual FMassEntityHandle AcquireOne() override;
		using IEntityStorageInterface::Acquire;
		virtual int32 Acquire(TArrayView<FMassEntityHandle> OutEntityHandles) override;
		virtual int32 Release(TConstArrayView<FMassEntityHandle> Handles) override;
		virtual int32 ReleaseOne(FMassEntityHandle Handle) override;
		virtual int32 ForceRelease(TConstArrayView<FMassEntityHandle> Handles) override;
		virtual int32 ForceReleaseOne(FMassEntityHandle Handle) override;
		virtual int32 Num() const override;
		virtual int32 ComputeFreeSize() const override;
#if WITH_MASSENTITY_DEBUG
		/** @return whether the assumptions are still valid */
		UE_API static bool DebugAssumptionsSelfTest();
#endif // WITH_MASSENTITY_DEBUG
	private:

		struct FEntityData
		{
			static constexpr int MaxGenerationBits = 30;
			static constexpr uint32 GenerationMask = (1u << MaxGenerationBits) - 1;
			static constexpr uint32 AllocatedBit = 1u << MaxGenerationBits;

			TSharedPtr<FMassArchetypeData> CurrentArchetype;
			/**
			 * Generation of the entity in this slot in the low MaxGenerationBits bits, and AllocatedBit, set while the slot is not free.
			 * Both live in one word: a reader copies State into a local once and takes the pair from that value.
			 * MarkAcquired and MarkReleasedFrom each write the pair with one assignment.
			 * State is a plain uint32, so the single load and the single store are what compilers emit, not a language guarantee.
			 * Neither is ordered with accesses to CurrentArchetype.
			 * Every acquire and every release advances the generation once, so an allocated slot's generation is odd and a free slot's even.
			 * Known limit: the counter wraps after 2^(MaxGenerationBits - 1) = 2^29 acquire and release cycles of one slot.
			 * ComputeNextState skips 0 on the wrap, which flips that parity.
			 * From then on a handle issued before the wrap can carry the serial number of the slot while it is free.
			 * Such a handle is rejected, as the slot is not allocated.
			 * After a second wrap it can match the slot while it is allocated to another entity.
			 */
			uint32 State = 0;

			~FEntityData();
			/** Converts EntityData state into a SerialNumber for public usage */
			int32 GetSerialNumber() const;

			/** @return The serial number held by a value read from State. */
			UE_REWRITE static int32 GetSerialNumber(const uint32 InState)
			{
				return static_cast<int32>(InState & GenerationMask);
			}

			/** @return Whether the slot is not free. */
			UE_REWRITE bool IsAllocated() const
			{
				return IsAllocated(State);
			}

			/** @return Whether a value read from State describes a slot that is not free. */
			UE_REWRITE static bool IsAllocated(const uint32 InState)
			{
				return (InState & AllocatedBit) != 0;
			}

			/**
			 * Computes the value State takes on an acquire or a release.
			 * FMassEntityHandle::IsSet treats SerialNumber == 0 as unset, so a slot in use must never report it.
			 * @param InState A value read from State.
			 * @param bAllocated Whether the slot is allocated from now on.
			 * @return InState advanced by one generation, skipping 0 when the counter wraps, with the allocated flag set to bAllocated.
			 */
			static constexpr uint32 ComputeNextState(const uint32 InState, const bool bAllocated)
			{
				const uint32 Generation = (InState + 1) & GenerationMask;
				return (Generation != 0 ? Generation : 1) | (bAllocated ? AllocatedBit : 0);
			}

			/**
			 * Advances the generation and sets the allocated flag.
			 * Every change of State goes through MarkAcquired or MarkReleasedFrom.
			 */
			void MarkAcquired();

			/**
			 * Advances the generation and clears the allocated flag, starting from a value the caller already read from State.
			 * The caller's checks and the update thus use one read.
			 * @param InState The value the caller read from State.
			 */
			void MarkReleasedFrom(uint32 InState);

			bool operator==(const FEntityData& Other) const;
		};

		EEntityState GetEntityStateInternal(const FEntityData& EntityData) const;

		FEntityData& LookupEntity(int32 Index);
		const FEntityData& LookupEntity(int32 Index) const;

		/**
		 * Validating counterpart to LookupEntity, for callers that have not already established the index is usable.
		 * Reads the EntityPages slot once, serving as both the publication test and the page pointer.
		 * @param Index Entity index to resolve. Negative and out-of-range values are rejected rather than asserted on.
		 * @return The entity data at Index, or null if Index is out of range or names a page that has not been published.
		 */
		FEntityData* TryLookupEntity(int32 Index);
		const FEntityData* TryLookupEntity(int32 Index) const;

		/** Returns size of a page in bytes */
		uint64 ComputePageSize() const;

		/**
		 * @return whether the operation was successful. Returns false once the requested page index reaches
		 *	MaxEntityCount / MaxEntitiesPerPage - 1, leaving one page of entity indices below MaxEntityCount unusable.
		 */
		bool AddPage();

		/** Number of allocated Entities (only used for viewing in the debugger). */
		uint32 EntityCount = 0;
		uint32 MaximumEntityCountShift = 0;
		uint32 MaxEntitiesPerPage = 0;
		uint32 MaxEntitiesPerPageShift = 0;
		/**
		 * Number of allocated pages, written only in AddPage under FreeListMutex and PageAllocateMutex.
		 * A bound, not the publication point: pages are published through the EntityPages slots.
		 * A reader that bounds a loop by an acquire load here observes every counted slot and its page.
		 */
		std::atomic<uint32> PageCount = 0;
		/** ALWAYS acquire FreeListMutex before this one */
		UE::FTransactionallySafeMutex PageAllocateMutex;
		/** Length of the EntityPages array, and the bound every unlocked slot read is tested against. */
		uint32 PagePointerCount = 0;
		/**
		 * Array of PagePointerCount page pointers, null until their page is allocated.
		 * A slot's release store in AddPage is the page's publication point, and a null slot means the page is not published.
		 * Slot loads are relaxed; see the page-publication notes at the top of EntityManagerStorage.cpp.
		 */
		std::atomic<FEntityData*>* EntityPages = nullptr;

		TArray<int32> EntityFreeIndexList;
		/** Mutable so the const debug stats read can take it. */
		mutable UE::FTransactionallySafeMutex FreeListMutex;
	};

} // namespace UE::Mass

#undef UE_API
