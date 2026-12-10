// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AITestsCommon.h"
#include "StructUtils/SharedStruct.h"
#include "UObject/Class.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityElementTypes.h"
#include "Mass/SparseElementsStorage.h"
#include "MassEntityTestTypes.h"

#define LOCTEXT_NAMESPACE "MassTest"

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::Test::SparseStorage
{
	struct FSparseStorageTestBase : FEntityTestBase
	{
		/** Creates a transient sparse fragment type, guaranteed to have no element type index minted for it yet. */
		UScriptStruct& CreateSparseFragmentType()
		{
			const FName TypeName = MakeUniqueObjectName(GetTransientPackage(), UScriptStruct::StaticClass(), TEXT("SparseStorageTestFragment"));
			UScriptStruct* NewType = NewObject<UScriptStruct>(GetTransientPackage(), TypeName);
			check(NewType);
			NewType->SetSuperStruct(FMassSparseFragment::StaticStruct());
			NewType->Bind();
			NewType->PrepareCppStructOps();
			NewType->StaticLink(/*bRelinkExistingProperties=*/true);
			AddAutoDestroyObject(*NewType);
			return *NewType;
		}

		/**
		 * The storage only ever reads FMassEntityHandle::Index, and these tests need to place elements at chosen
		 * chunk-relative indices, which entities created through the entity manager cannot guarantee.
		 */
		static FMassEntityHandle MakeIndexHandle(const int32 Index)
		{
			return FMassEntityHandle(Index, /*InSerialNumber=*/1);
		}
	};

	struct FSparseElements_Storage_QueriesDontRegisterType : FSparseStorageTestBase
	{
		virtual bool InstantTest() override
		{
			FSparseElementsStorage Storage;
			const FMassEntityHandle EntityHandle = EntityManager->CreateEntity(IntsArchetype);
			UScriptStruct& NewType = CreateSparseFragmentType();

			const int32 RegisteredTypesCount = FMassElementBitSet::GetMaxNum();

			const FSparseElementsStorage& ConstStorage = Storage;
			AITEST_EQUAL(TEXT("Never-added type has no instances"), static_cast<int32>(ConstStorage.GetNumElementsOfType(&NewType)), 0);
			AITEST_FALSE(TEXT("Never-added type has no instances at all"), ConstStorage.HasAnyElementsOfType(&NewType));
			AITEST_FALSE(TEXT("Fetching a never-added type's data results in an invalid view")
				, ConstStorage.GetElementDataForEntity(EntityHandle, &NewType).IsValid());
			AITEST_FALSE(TEXT("Fetching a never-added type's mutable data results in an invalid view")
				, Storage.GetMutableElementDataForEntity(EntityHandle, &NewType).IsValid());
			AITEST_FALSE(TEXT("Removing a never-added type's element fails"), Storage.RemoveElementFromEntity(EntityHandle, &NewType));

			AITEST_EQUAL(TEXT("Read-only queries do not mint an element type index for the queried type")
				, FMassElementBitSet::GetMaxNum(), RegisteredTypesCount);

			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FSparseElements_Storage_QueriesDontRegisterType, "System.Mass.Sparse.Storage.QueriesDontRegisterType");

	/**
	 * A type with no element type index gets no pool, and every add path has to survive that.
	 * The element bitset reports INDEX_NONE for FNeutralizedStructSentinel in every config.
	 * With WITH_STRUCTUTILS_DEBUG on it does so without reporting an error itself, which isolates the storage's own guard.
	 */
	struct FSparseElements_Storage_TypeWithoutIndex : FSparseStorageTestBase
	{
		virtual bool InstantTest() override
		{
			// tolerated rather than expected: the sentinel short-circuits to INDEX_NONE without reporting only while
			// WITH_STRUCTUTILS_DEBUG is on, and the tracker's own report is a once-per-site one either way
			GetTestRunner().AddExpectedErrorPlain(TEXT("fails the validation test"), EAutomationExpectedErrorFlags::Contains, /*Occurrences=*/-1);

			const UScriptStruct* IndexlessType = FNeutralizedStructSentinel::StaticStruct();
			AITEST_EQUAL(TEXT("The type used has no element type index"), FMassElementBitSet::GetTypeIndex(IndexlessType), INDEX_NONE);

			FSparseElementsStorage Storage;
			const FMassEntityHandle EntityHandle = MakeIndexHandle(0);

			{
				MASS_SCOPED_ENSURE_TEST(TEXT("cannot host sparse elements"), 2);

				AITEST_FALSE(TEXT("Adding an element of an indexless type produces an invalid view")
					, Storage.AddElementToEntity(EntityHandle, IndexlessType).IsValid());

				FSparseElementsStorage::FTypeConfig Config(IndexlessType);
				Storage.ConfigureType(IndexlessType, Config);
			}

			AITEST_EQUAL(TEXT("Nothing got stored for the indexless type"), static_cast<int32>(Storage.GetNumElementsOfType(IndexlessType)), 0);
			AITEST_FALSE(TEXT("Iterating an indexless type yields nothing"), bool(Storage.CreateElementIterator(IndexlessType)));

			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FSparseElements_Storage_TypeWithoutIndex, "System.Mass.Sparse.Storage.TypeWithoutIndex");

	/**
	 * A sparse element's destructor that adds or removes sparse elements is reported, once per pool add, pool remove, or populated pool destroyed.
	 * Those calls still take effect, so the test keeps them clear of pool creation.
	 */
	struct FSparseElements_Storage_DestructorReentryIsReported : FSparseStorageTestBase
	{
		virtual bool InstantTest() override
		{
			const UScriptStruct* HookType = FTestFragment_SparseDestructorHook::StaticStruct();
			const UScriptStruct* IntType = FTestFragment_SparseInt::StaticStruct();

			FSparseElementsStorage Storage;
			(void)Storage.AddElementToEntity(MakeIndexHandle(0), HookType);
			(void)Storage.AddElementToEntity(MakeIndexHandle(1), IntType);

			ON_SCOPE_EXIT
			{
				FTestFragment_SparseDestructorHook::OnDestroyed = nullptr;
			};
			FTestFragment_SparseDestructorHook::OnDestroyed = [&Storage, IntType]()
			{
				Storage.RemoveElementFromEntity(MakeIndexHandle(1), IntType);
				(void)Storage.AddElementToEntity(MakeIndexHandle(3), IntType);
			};

			{
				// the removal and the add made from the destructor
				MASS_SCOPED_ENSURE_TEST(TEXT("called from a sparse element's destructor, which must not add or remove sparse elements"), 2);

				AITEST_TRUE(TEXT("Removing the element whose destructor calls back into the storage succeeds")
					, Storage.RemoveElementFromEntity(MakeIndexHandle(0), HookType));

				// the same calls made once the destructor has returned are not reported
				(void)Storage.AddElementToEntity(MakeIndexHandle(1), IntType);
				Storage.RemoveElementFromEntity(MakeIndexHandle(1), IntType);
			}

			// dropping the hook type's pool runs the destructor from the pool's own destructor
			(void)Storage.AddElementToEntity(MakeIndexHandle(0), HookType);
			FMassElementBitSet HookTypeBits;
			HookTypeBits.Add(HookType);
			FMassElementBitSet IntTypeBits;
			IntTypeBits.Add(IntType);
			FTestFragment_SparseDestructorHook::OnDestroyed = [&Storage, &IntTypeBits]()
			{
				Storage.DropTypePools(IntTypeBits);
			};
			// the drop made from the destructor, then the populated pool it destroys
			MASS_SCOPED_ENSURE_TEST(TEXT("which must not destroy sparse element pools"), 1);
			MASS_SCOPED_ENSURE_TEST(TEXT("populated pool destroyed from a sparse element's destructor"), 1);
			Storage.DropTypePools(HookTypeBits);
			AITEST_FALSE(TEXT("The destructor ran while the hook type's pool was dropped"), bool(FTestFragment_SparseDestructorHook::OnDestroyed));

			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FSparseElements_Storage_DestructorReentryIsReported, "System.Mass.Sparse.Storage.DestructorReentryIsReported");

	/**
	 * A sparse element's destructor that drops pools is reported even when the dropped pools hold no element.
	 * The destructor is that of its pool's last element, and the pools it drops belong to another storage:
	 * dropping the pool of the element being removed frees the chunk that the removal is still writing to.
	 */
	struct FSparseElements_Storage_PoolDropFromDestructorIsReported : FSparseStorageTestBase
	{
		virtual bool InstantTest() override
		{
			const UScriptStruct* HookType = FTestFragment_SparseDestructorHook::StaticStruct();
			const UScriptStruct* IntType = FTestFragment_SparseInt::StaticStruct();

			FSparseElementsStorage Storage;
			(void)Storage.AddElementToEntity(MakeIndexHandle(0), HookType);

			// a pool without elements, so that destroying it reports nothing by itself
			FSparseElementsStorage OtherStorage;
			FSparseElementsStorage::FTypeConfig Config(IntType);
			OtherStorage.ConfigureType(IntType, Config);
			FMassElementBitSet IntTypeBits;
			IntTypeBits.Add(IntType);

			ON_SCOPE_EXIT
			{
				FTestFragment_SparseDestructorHook::OnDestroyed = nullptr;
			};
			FTestFragment_SparseDestructorHook::OnDestroyed = [&OtherStorage, &IntTypeBits]()
			{
				OtherStorage.DropTypePools(IntTypeBits);
				OtherStorage.Deinitialize();
			};

			// the drop and the deinitialization made from the destructor
			MASS_SCOPED_ENSURE_TEST(TEXT("which must not destroy sparse element pools"), 2);

			AITEST_TRUE(TEXT("Removing the pool's last element succeeds"), Storage.RemoveElementFromEntity(MakeIndexHandle(0), HookType));
			AITEST_EQUAL(TEXT("The pool's last element is gone"), static_cast<int32>(Storage.GetNumElementsOfType(HookType)), 0);

			// the same calls made once the destructor has returned are not reported
			OtherStorage.DropTypePools(IntTypeBits);
			OtherStorage.Deinitialize();

			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FSparseElements_Storage_PoolDropFromDestructorIsReported
		, "System.Mass.Sparse.Storage.PoolDropFromDestructorIsReported");

	/**
	 * Adding at a high entity index grows the chunk array over the whole range, leaving every chunk below the target chunk uninitialized.
	 */
	struct FSparseElements_Storage_GapChunksAreQueryable : FSparseStorageTestBase
	{
		virtual bool InstantTest() override
		{
			constexpr int32 ElementsPerChunk = 32;
			constexpr int32 OccupiedIndex = 3 * ElementsPerChunk;
			const UScriptStruct* ElementType = FTestFragment_SparseInt::StaticStruct();

			FSparseElementsStorage Storage;
			FSparseElementsStorage::FTypeConfig Config(ElementType);
			Config.SetElementsPerChunk(ElementsPerChunk);
			Storage.ConfigureType(ElementType, Config);

			Storage.AddElementToEntity<FTestFragment_SparseInt>(MakeIndexHandle(OccupiedIndex)).Value = OccupiedIndex;
#if WITH_MASSENTITY_DEBUG
			{
				const FSparseElementsStorage::FDebugPoolLayout Layout = Storage.DebugGetPoolLayout(ElementType);
				AITEST_EQUAL(TEXT("The chunk array spans the target chunk's index"), Layout.NumChunks, 4);
				AITEST_EQUAL(TEXT("Only the target chunk holds an allocation"), Layout.NumAllocatedChunks, 1);
			}
#endif // WITH_MASSENTITY_DEBUG

			const FSparseElementsStorage& ConstStorage = Storage;
			for (int32 Index = 0; Index < OccupiedIndex; ++Index)
			{
				AITEST_FALSE(TEXT("Querying a gap chunk's entity index yields an invalid view")
					, ConstStorage.GetElementDataForEntity(MakeIndexHandle(Index), ElementType).IsValid());
				AITEST_FALSE(TEXT("Querying a gap chunk's entity index yields an invalid mutable view")
					, Storage.GetMutableElementDataForEntity(MakeIndexHandle(Index), ElementType).IsValid());
			}
			AITEST_TRUE(TEXT("The occupied index is still readable")
				, ConstStorage.GetElementDataForEntity(MakeIndexHandle(OccupiedIndex), ElementType).IsValid());

			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FSparseElements_Storage_GapChunksAreQueryable, "System.Mass.Sparse.Storage.GapChunksAreQueryable");

	/** The instance batch adds store nothing for a payload that is not a sparse fragment type. */
	struct FSparseElements_Storage_BatchAddRejectsNonSparsePayload : FSparseStorageTestBase
	{
		virtual bool InstantTest() override
		{
			const UScriptStruct* NonSparseType = FTestFragment_Int::StaticStruct();
			const FMassEntityHandle EntityHandles[] = { MakeIndexHandle(0), MakeIndexHandle(1) };
			TArray<FTestFragment_Int> Payload;
			Payload.AddDefaulted(UE_ARRAY_COUNT(EntityHandles));
			const FTestFragment_Int Instance;

			FSparseElementsStorage Storage;
			{
				MASS_SCOPED_ENSURE_TEST(TEXT("is not a sparse fragment type"), 3);

				const FStructArrayView PayloadView(Payload);
				Storage.BatchAddElementInstancesToEntities(EntityHandles, PayloadView);
				Storage.BatchAddElementInstancesToEntities(EntityHandles, FStructArrayView(Payload));
				Storage.BatchAddElementInstancesToEntities(EntityHandles, FConstStructView::Make(Instance));
			}

			AITEST_EQUAL(TEXT("Nothing got stored for the non-sparse type"), static_cast<int32>(Storage.GetNumElementsOfType(NonSparseType)), 0);
			AITEST_FALSE(TEXT("No element is reported for the first entity")
				, Storage.GetElementDataForEntity(EntityHandles[0], NonSparseType).IsValid());

			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FSparseElements_Storage_BatchAddRejectsNonSparsePayload, "System.Mass.Sparse.Storage.BatchAddRejectsNonSparsePayload");

	/**
	 * An iterator whose element was removed stays valid and hands out an invalid view.
	 * Covers an iterator incremented past its removed element, onto the next element and to exhaustion.
	 */
	struct FSparseElements_Storage_IteratorViewInvalidAfterRemoval : FSparseStorageTestBase
	{
		virtual bool InstantTest() override
		{
			constexpr int32 ElementsPerChunk = 32;
			constexpr int32 LowIndex = 3;
			// in LowIndex's chunk
			constexpr int32 NeighborIndex = 5;
			constexpr int32 HighIndex = 2 * ElementsPerChunk + 3;
			const UScriptStruct* ElementType = FTestFragment_SparseInt::StaticStruct();

			FSparseElementsStorage Storage;
			FSparseElementsStorage::FTypeConfig Config(ElementType);
			Config.SetElementsPerChunk(ElementsPerChunk);
			Storage.ConfigureType(ElementType, Config);
			Storage.AddElementToEntity<FTestFragment_SparseInt>(MakeIndexHandle(LowIndex)).Value = LowIndex;
			Storage.AddElementToEntity<FTestFragment_SparseInt>(MakeIndexHandle(NeighborIndex)).Value = NeighborIndex;
			Storage.AddElementToEntity<FTestFragment_SparseInt>(MakeIndexHandle(HighIndex)).Value = HighIndex;

			const FSparseElementIterator LowIt = Storage.CreateElementIterator(ElementType);
			AITEST_TRUE(TEXT("The iterator starts on an element"), bool(LowIt));
			AITEST_EQUAL(TEXT("The iterator starts on the lowest element's entity index"), LowIt.GetEntityIndex(), LowIndex);

			AITEST_TRUE(TEXT("Removing the lower element succeeds"), Storage.RemoveElementFromEntity(MakeIndexHandle(LowIndex), ElementType));
			AITEST_TRUE(TEXT("The iterator stays valid when its element is removed"), bool(LowIt));
			{
				MASS_SCOPED_ENSURE_TEST(TEXT("no element at the iterator's position"), 1);
				AITEST_FALSE(TEXT("The view of a removed element is invalid"), LowIt.GetElementView().IsValid());
			}
			FSparseElementIterator NextIt = LowIt;
			++NextIt;
			AITEST_TRUE(TEXT("An iterator incremented past its removed element finds an element"), bool(NextIt));
			AITEST_EQUAL(TEXT("The incremented iterator is on the neighbor's entity index"), NextIt.GetEntityIndex(), NeighborIndex);

			FSparseElementIterator HighIt = Storage.CreateElementIterator(ElementType);
			++HighIt;
			AITEST_TRUE(TEXT("A new iterator advanced past the neighbor finds the highest element"), bool(HighIt));
			AITEST_EQUAL(TEXT("The advanced iterator is on the highest element's entity index"), HighIt.GetEntityIndex(), HighIndex);

			AITEST_TRUE(TEXT("Removing the highest element succeeds"), Storage.RemoveElementFromEntity(MakeIndexHandle(HighIndex), ElementType));
			++HighIt;
			AITEST_FALSE(TEXT("An iterator incremented past its removed element, the last one, is exhausted"), bool(HighIt));
			{
				MASS_SCOPED_ENSURE_TEST(TEXT("the iterator is exhausted or default-constructed"), 1);
				AITEST_FALSE(TEXT("The view through an exhausted iterator is invalid"), HighIt.GetElementView().IsValid());
			}

			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FSparseElements_Storage_IteratorViewInvalidAfterRemoval, "System.Mass.Sparse.Storage.IteratorViewInvalidAfterRemoval");

	/**
	 * Removing each element as the iterator visits it leaves the iterator able to reach every remaining element.
	 * Covers a run of uninitialized chunks between elements, and an exhausted iterator after the pool grew past the end it reached.
	 */
	struct FSparseElements_Storage_IteratorRemoveWhileIterating : FSparseStorageTestBase
	{
		virtual bool InstantTest() override
		{
			constexpr int32 ElementsPerChunk = 32;
			// one element per chunk, the last one past a run of chunks that were never initialized
			const int32 Indices[] = { 3, ElementsPerChunk + 3, 40 * ElementsPerChunk + 3 };
			const UScriptStruct* ElementType = FTestFragment_SparseInt::StaticStruct();

			FSparseElementsStorage Storage;
			FSparseElementsStorage::FTypeConfig Config(ElementType);
			Config.SetElementsPerChunk(ElementsPerChunk);
			Storage.ConfigureType(ElementType, Config);
			for (const int32 Index : Indices)
			{
				Storage.AddElementToEntity<FTestFragment_SparseInt>(MakeIndexHandle(Index)).Value = Index;
			}

			int32 NumVisited = 0;
			FSparseElementIterator It = Storage.CreateElementIterator(ElementType);
			for (; It; ++It)
			{
				AITEST_TRUE(TEXT("The iterator visits no more elements than were added"), NumVisited < static_cast<int32>(UE_ARRAY_COUNT(Indices)));
				AITEST_EQUAL(TEXT("Elements are visited in entity index order"), It.GetEntityIndex(), Indices[NumVisited]);
				++NumVisited;
				AITEST_TRUE(TEXT("Removing the element under the iterator succeeds")
					, Storage.RemoveElementFromEntity(MakeIndexHandle(It.GetEntityIndex()), ElementType));
			}
			AITEST_EQUAL(TEXT("Every element was visited although each visit removed the iterator's element")
				, NumVisited, static_cast<int32>(UE_ARRAY_COUNT(Indices)));
			AITEST_EQUAL(TEXT("Every visited element was removed"), static_cast<int32>(Storage.GetNumElementsOfType(ElementType)), 0);

			Storage.AddElementToEntity<FTestFragment_SparseInt>(MakeIndexHandle(80 * ElementsPerChunk + 3));
			++It;
			AITEST_FALSE(TEXT("An exhausted iterator stays exhausted after the pool grew"), bool(It));

			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FSparseElements_Storage_IteratorRemoveWhileIterating, "System.Mass.Sparse.Storage.IteratorRemoveWhileIterating");

	/**
	 * The iterator finds every element of chunks whose occupation mask spans several words.
	 * Covers elements on both sides of each word boundary and of the chunk boundary, and elements removed ahead of the iterator.
	 */
	struct FSparseElements_Storage_IteratorScansMultiWordChunks : FSparseStorageTestBase
	{
		virtual bool InstantTest() override
		{
			constexpr int32 ElementsPerChunk = 128;
			const int32 Indices[] = { 0, 31, 32, 63, 64, 127, 128, 255 };
			const UScriptStruct* ElementType = FTestFragment_SparseInt::StaticStruct();

			FSparseElementsStorage Storage;
			FSparseElementsStorage::FTypeConfig Config(ElementType);
			Config.SetElementsPerChunk(ElementsPerChunk);
			Storage.ConfigureType(ElementType, Config);
			for (const int32 Index : Indices)
			{
				Storage.AddElementToEntity<FTestFragment_SparseInt>(MakeIndexHandle(Index)).Value = Index;
			}

			int32 NumVisited = 0;
			for (FSparseElementIterator It = Storage.CreateElementIterator(ElementType); It; ++It)
			{
				AITEST_TRUE(TEXT("The iterator visits no more elements than were added"), NumVisited < static_cast<int32>(UE_ARRAY_COUNT(Indices)));
				AITEST_EQUAL(TEXT("Elements are visited in entity index order"), It.GetEntityIndex(), Indices[NumVisited]);
				++NumVisited;
			}
			AITEST_EQUAL(TEXT("Every element was visited"), NumVisited, static_cast<int32>(UE_ARRAY_COUNT(Indices)));

			FSparseElementIterator It = Storage.CreateElementIterator(ElementType);
			AITEST_TRUE(TEXT("Removing the last element of the first word succeeds")
				, Storage.RemoveElementFromEntity(MakeIndexHandle(31), ElementType));
			AITEST_TRUE(TEXT("Removing the first element of the second word succeeds")
				, Storage.RemoveElementFromEntity(MakeIndexHandle(32), ElementType));
			++It;
			AITEST_TRUE(TEXT("The iterator finds an element past the removed ones"), bool(It));
			AITEST_EQUAL(TEXT("The iterator skips the removed elements"), It.GetEntityIndex(), 63);

			// 10 is behind the iterator's position, 100 in the iterator's chunk, the last one in a chunk the pool does not hold yet
			Storage.AddElementToEntity<FTestFragment_SparseInt>(MakeIndexHandle(10));
			Storage.AddElementToEntity<FTestFragment_SparseInt>(MakeIndexHandle(100));
			Storage.AddElementToEntity<FTestFragment_SparseInt>(MakeIndexHandle(3 * ElementsPerChunk + 5));
			const int32 Remaining[] = { 64, 100, 127, 128, 255, 3 * ElementsPerChunk + 5 };
			int32 NumRemainingVisited = 0;
			for (++It; It; ++It)
			{
				AITEST_TRUE(TEXT("The iterator visits no more elements than lie past its position")
					, NumRemainingVisited < static_cast<int32>(UE_ARRAY_COUNT(Remaining)));
				AITEST_EQUAL(TEXT("Elements past the iterator's position are visited in entity index order, the ones added during iteration included")
					, It.GetEntityIndex(), Remaining[NumRemainingVisited]);
				++NumRemainingVisited;
			}
			AITEST_EQUAL(TEXT("Every element past the iterator's position was visited")
				, NumRemainingVisited, static_cast<int32>(UE_ARRAY_COUNT(Remaining)));

			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FSparseElements_Storage_IteratorScansMultiWordChunks, "System.Mass.Sparse.Storage.IteratorScansMultiWordChunks");

#if WITH_MASSENTITY_DEBUG
	/**
	 * Chunk memory has to honour the element type's alignment, not FMemory::Malloc's default.
	 * The alignment check on the returned memory is best-effort: allocators often align a block past what was asked.
	 * The assertion that decides is on the alignment the chunk records when it allocates, which exists only with WITH_MASSENTITY_DEBUG.
	 */
	struct FSparseElements_Storage_ChunkAlignment : FSparseStorageTestBase
	{
		virtual bool InstantTest() override
		{
			constexpr int32 ElementsPerChunk = 32;
			constexpr int32 NumChunks = 8;
			const UScriptStruct* ElementType = FTestFragment_SparseOverAligned::StaticStruct();
			const int32 ElementAlignment = ElementType->GetMinAlignment();
			AITEST_TRUE(TEXT("The test type's alignment exceeds what a default-aligned allocation guarantees"), ElementAlignment >= 32);
			AITEST_EQUAL(TEXT("The test type's size keeps the chunk size off a power of two")
				, ElementType->GetStructureSize() * ElementsPerChunk, 3072);

			FSparseElementsStorage Storage;
			FSparseElementsStorage::FTypeConfig Config(ElementType);
			AITEST_EQUAL(TEXT("Requested chunk size is used verbatim")
				, static_cast<int32>(Config.SetElementsPerChunk(ElementsPerChunk)), ElementsPerChunk);
			Storage.ConfigureType(ElementType, Config);

			// one allocation per chunk, so several allocations get sampled
			// element 0 sits on a chunk's base pointer, element 1 one stride along, so both catch a misaligned base
			for (int32 ChunkIndex = 0; ChunkIndex < NumChunks; ++ChunkIndex)
			{
				for (int32 ElementIndex = 0; ElementIndex < 2; ++ElementIndex)
				{
					const FStructView View = Storage.AddElementToEntity(MakeIndexHandle(ChunkIndex * ElementsPerChunk + ElementIndex), ElementType);
					AITEST_TRUE(TEXT("View of added over-aligned element is valid"), View.IsValid());
					AITEST_TRUE(TEXT("Over-aligned element's memory honours the type's alignment"), IsAligned(View.GetMemory(), ElementAlignment));
				}
			}
			const FSparseElementsStorage::FDebugPoolLayout Layout = Storage.DebugGetPoolLayout(ElementType);
			AITEST_EQUAL(TEXT("Every sampled chunk got its own allocation"), Layout.NumAllocatedChunks, NumChunks);
			AITEST_EQUAL(TEXT("Every chunk allocation requested the element type's alignment"), Layout.ChunkMallocAlignment, ElementAlignment);

			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FSparseElements_Storage_ChunkAlignment, "System.Mass.Sparse.Storage.ChunkAlignment");
#endif // WITH_MASSENTITY_DEBUG

} // namespace UE::Mass::Test::SparseStorage

UE_ENABLE_OPTIMIZATION_SHIP

#undef LOCTEXT_NAMESPACE
