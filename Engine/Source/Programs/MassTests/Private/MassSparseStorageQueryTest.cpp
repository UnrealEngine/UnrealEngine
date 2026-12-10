// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassEntityLLTFixture.h"
#include "MassEntityLLTTypes.h"
#include "Mass/EntityElementTypes.h"
#include "Misc/ScopeExit.h"
#include "Mass/EntityManager.h"
#include "Mass/SparseElementsStorage.h"
#include "StructUtils/SharedStruct.h"
#include "StructUtils/StructArrayView.h"
#include "UObject/Class.h"

#include "TestHarness.h"


UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::LLT
{

namespace SparseStorage
{
	/** Transient sparse fragment type, guaranteed to have no element type index minted for it yet, rooted for the scope. */
	struct FScopedSparseFragmentType
	{
		FScopedSparseFragmentType()
		{
			UObject* Outer = GetTransientPackageAsObject();
			const FName TypeName = MakeUniqueObjectName(Outer, UScriptStruct::StaticClass(), TEXT("SparseStorageTestFragment"));
			Type = NewObject<UScriptStruct>(Outer, TypeName);
			check(Type);
			Type->SetSuperStruct(FMassSparseFragment::StaticStruct());
			Type->Bind();
			Type->PrepareCppStructOps();
			Type->StaticLink(/*bRelinkExistingProperties=*/true);
			Type->AddToRoot();
		}

		~FScopedSparseFragmentType()
		{
			Type->RemoveFromRoot();
		}

		FScopedSparseFragmentType(const FScopedSparseFragmentType&) = delete;
		FScopedSparseFragmentType& operator=(const FScopedSparseFragmentType&) = delete;

		UScriptStruct* Type = nullptr;
	};

	/**
	 * The storage only ever reads FMassEntityHandle::Index, and these tests need to place elements at chosen
	 * chunk-relative indices, which entities created through the entity manager cannot guarantee.
	 */
	static FMassEntityHandle MakeIndexHandle(const int32 Index)
	{
		return FMassEntityHandle(Index, /*InSerialNumber=*/1);
	}
} // namespace SparseStorage

//-----------------------------------------------------------------------------
// FSparseElements_Storage_QueriesDontRegisterType
//-----------------------------------------------------------------------------
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::SparseElements::Storage::QueriesDontRegisterType", "[Mass][SparseElements]")
{
	FSparseElementsStorage Storage;
	const FMassEntityHandle EntityHandle = EntityManager->CreateEntity(IntsArchetype);
	const SparseStorage::FScopedSparseFragmentType ScopedType;
	const UScriptStruct* NewType = ScopedType.Type;

	const int32 RegisteredTypesCount = FMassElementBitSet::GetMaxNum();

	const FSparseElementsStorage& ConstStorage = Storage;
	INFO("Never-added type has no instances");
	CHECK(static_cast<int32>(ConstStorage.GetNumElementsOfType(NewType)) == 0);
	INFO("Never-added type has no instances at all");
	CHECK_FALSE(ConstStorage.HasAnyElementsOfType(NewType));
	INFO("Fetching a never-added type's data results in an invalid view");
	CHECK_FALSE(ConstStorage.GetElementDataForEntity(EntityHandle, NewType).IsValid());
	INFO("Fetching a never-added type's mutable data results in an invalid view");
	CHECK_FALSE(Storage.GetMutableElementDataForEntity(EntityHandle, NewType).IsValid());
	INFO("Removing a never-added type's element fails");
	CHECK_FALSE(Storage.RemoveElementFromEntity(EntityHandle, NewType));

	INFO("Read-only queries do not mint an element type index for the queried type");
	CHECK(FMassElementBitSet::GetMaxNum() == RegisteredTypesCount);
}

//-----------------------------------------------------------------------------
// FSparseElements_Storage_TypeWithoutIndex
//-----------------------------------------------------------------------------
/**
 * A type with no element type index gets no pool, and every add path has to survive that.
 * The element bitset reports INDEX_NONE for FNeutralizedStructSentinel in every config.
 * With WITH_STRUCTUTILS_DEBUG on it does so without reporting an error itself, which isolates the storage's own guard.
 */
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::SparseElements::Storage::TypeWithoutIndex", "[Mass][SparseElements]")
{
	static const TCHAR* const CannotHostEnsureText = TEXT("cannot host sparse elements");
	// tolerated rather than expected: the sentinel short-circuits to INDEX_NONE without reporting only while
	// WITH_STRUCTUTILS_DEBUG is on, so the tracker's own report is absorbed and its count is not asserted
	static const TCHAR* const TrackerRejectionEnsureText = TEXT("fails the validation test");

	const UScriptStruct* IndexlessType = FNeutralizedStructSentinel::StaticStruct();

	FSparseElementsStorage Storage;
	const FMassEntityHandle EntityHandle = SparseStorage::MakeIndexHandle(0);

	FEnsureTally Rejections({ CannotHostEnsureText, TrackerRejectionEnsureText });
	{
		FReArmedEnsureScope EnsureScope(Rejections.MakeFilter());

		INFO("The type used has no element type index");
		CHECK(FMassElementBitSet::GetTypeIndex(IndexlessType) == INDEX_NONE);

		INFO("Adding an element of an indexless type produces an invalid view");
		CHECK_FALSE(Storage.AddElementToEntity(EntityHandle, IndexlessType).IsValid());

		FSparseElementsStorage::FTypeConfig Config(IndexlessType);
		Storage.ConfigureType(IndexlessType, Config);

		INFO("Nothing got stored for the indexless type");
		CHECK(static_cast<int32>(Storage.GetNumElementsOfType(IndexlessType)) == 0);
		INFO("Iterating an indexless type yields nothing");
		CHECK_FALSE(bool(Storage.CreateElementIterator(IndexlessType)));
	}
	INFO("The add and the configuration are each expected to report the indexless type once");
	CHECK(Rejections.GetCount(CannotHostEnsureText) == 2);
}

//-----------------------------------------------------------------------------
// FSparseElements_Storage_DestructorReentryIsReported
//-----------------------------------------------------------------------------
/**
 * A sparse element's destructor that adds or removes sparse elements is reported, once per pool add, pool remove, or populated pool destroyed.
 * Those calls still take effect, so the test keeps them clear of pool creation.
 */
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::SparseElements::Storage::DestructorReentryIsReported", "[Mass][SparseElements]")
{
	const UScriptStruct* HookType = FTestFragment_SparseDestructorHook::StaticStruct();
	const UScriptStruct* IntType = FTestFragment_SparseInt::StaticStruct();

	FSparseElementsStorage Storage;
	(void)Storage.AddElementToEntity(SparseStorage::MakeIndexHandle(0), HookType);
	(void)Storage.AddElementToEntity(SparseStorage::MakeIndexHandle(1), IntType);

	ON_SCOPE_EXIT
	{
		FTestFragment_SparseDestructorHook::OnDestroyed = nullptr;
	};
	FTestFragment_SparseDestructorHook::OnDestroyed = [&Storage, IntType]()
	{
		Storage.RemoveElementFromEntity(SparseStorage::MakeIndexHandle(1), IntType);
		(void)Storage.AddElementToEntity(SparseStorage::MakeIndexHandle(3), IntType);
	};

	static const TCHAR* const ReentryEnsureText = TEXT("from a sparse element's destructor");
	{
		FReArmedEnsureScope EnsureScope(EnsureMessageContains(ReentryEnsureText));
		INFO("Removing the element whose destructor calls back into the storage succeeds");
		CHECK(Storage.RemoveElementFromEntity(SparseStorage::MakeIndexHandle(0), HookType));

		// the same calls made once the destructor has returned are not reported
		(void)Storage.AddElementToEntity(SparseStorage::MakeIndexHandle(1), IntType);
		Storage.RemoveElementFromEntity(SparseStorage::MakeIndexHandle(1), IntType);

		INFO("The removal and the add made from the destructor are each reported");
		CHECK(EnsureScope.GetCount() == 2);
	}

	// dropping the hook type's pool runs the destructor from the pool's own destructor
	(void)Storage.AddElementToEntity(SparseStorage::MakeIndexHandle(0), HookType);
	FMassElementBitSet HookTypeBits;
	HookTypeBits.Add(HookType);
	FMassElementBitSet IntTypeBits;
	IntTypeBits.Add(IntType);
	FTestFragment_SparseDestructorHook::OnDestroyed = [&Storage, &IntTypeBits]()
	{
		Storage.DropTypePools(IntTypeBits);
	};
	{
		FReArmedEnsureScope EnsureScope(EnsureMessageContains(ReentryEnsureText));
		Storage.DropTypePools(HookTypeBits);
		INFO("The drop made from the destructor and the populated pool it destroys are each reported");
		CHECK(EnsureScope.GetCount() == 2);
	}
}

//-----------------------------------------------------------------------------
// FSparseElements_Storage_PoolDropFromDestructorIsReported
//-----------------------------------------------------------------------------
/**
 * A sparse element's destructor that drops pools is reported even when the dropped pools hold no element.
 * The destructor is that of its pool's last element, and the pools it drops belong to another storage:
 * dropping the pool of the element being removed frees the chunk that the removal is still writing to.
 */
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::SparseElements::Storage::PoolDropFromDestructorIsReported", "[Mass][SparseElements]")
{
	const UScriptStruct* HookType = FTestFragment_SparseDestructorHook::StaticStruct();
	const UScriptStruct* IntType = FTestFragment_SparseInt::StaticStruct();

	FSparseElementsStorage Storage;
	(void)Storage.AddElementToEntity(SparseStorage::MakeIndexHandle(0), HookType);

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

	{
		FReArmedEnsureScope EnsureScope(EnsureMessageContains(TEXT("which must not destroy sparse element pools")));
		INFO("Removing the pool's last element succeeds");
		CHECK(Storage.RemoveElementFromEntity(SparseStorage::MakeIndexHandle(0), HookType));
		INFO("The pool's last element is gone");
		CHECK(static_cast<int32>(Storage.GetNumElementsOfType(HookType)) == 0);

		// the same calls made once the destructor has returned are not reported
		OtherStorage.DropTypePools(IntTypeBits);
		OtherStorage.Deinitialize();

		INFO("The drop and the deinitialization made from the destructor are each reported");
		CHECK(EnsureScope.GetCount() == 2);
	}
}

//-----------------------------------------------------------------------------
// FSparseElements_Storage_GapChunksAreQueryable
//-----------------------------------------------------------------------------
/**
 * Adding at a high entity index grows the chunk array over the whole range, leaving every chunk below the target chunk uninitialized.
 */
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::SparseElements::Storage::GapChunksAreQueryable", "[Mass][SparseElements]")
{
	using SparseStorage::MakeIndexHandle;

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
		INFO("The chunk array spans the target chunk's index");
		CHECK(Layout.NumChunks == 4);
		INFO("Only the target chunk holds an allocation");
		CHECK(Layout.NumAllocatedChunks == 1);
	}
#endif // WITH_MASSENTITY_DEBUG

	const FSparseElementsStorage& ConstStorage = Storage;
	for (int32 Index = 0; Index < OccupiedIndex; ++Index)
	{
		INFO("Querying a gap chunk's entity index yields an invalid view");
		CHECK_FALSE(ConstStorage.GetElementDataForEntity(MakeIndexHandle(Index), ElementType).IsValid());
		INFO("Querying a gap chunk's entity index yields an invalid mutable view");
		CHECK_FALSE(Storage.GetMutableElementDataForEntity(MakeIndexHandle(Index), ElementType).IsValid());
	}
	INFO("The occupied index is still readable");
	CHECK(ConstStorage.GetElementDataForEntity(MakeIndexHandle(OccupiedIndex), ElementType).IsValid());
}

//-----------------------------------------------------------------------------
// FSparseElements_Storage_BatchAddRejectsNonSparsePayload
//-----------------------------------------------------------------------------
/** The instance batch adds store nothing for a payload that is not a sparse fragment type. */
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::SparseElements::Storage::BatchAddRejectsNonSparsePayload", "[Mass][SparseElements]")
{
	using SparseStorage::MakeIndexHandle;

	const UScriptStruct* NonSparseType = FTestFragment_Int::StaticStruct();
	const FMassEntityHandle EntityHandles[] = { MakeIndexHandle(0), MakeIndexHandle(1) };
	TArray<FTestFragment_Int> Payload;
	Payload.AddDefaulted(UE_ARRAY_COUNT(EntityHandles));
	const FTestFragment_Int Instance;

	FSparseElementsStorage Storage;
	{
		FReArmedEnsureScope EnsureScope(EnsureMessageContains(TEXT("is not a sparse fragment type")));

		const FStructArrayView PayloadView(Payload);
		Storage.BatchAddElementInstancesToEntities(EntityHandles, PayloadView);
		Storage.BatchAddElementInstancesToEntities(EntityHandles, FStructArrayView(Payload));
		Storage.BatchAddElementInstancesToEntities(EntityHandles, FConstStructView::Make(Instance));

		INFO("Each of the three instance batch adds is expected to report the non-sparse payload once");
		CHECK(EnsureScope.GetCount() == 3);
	}

	INFO("Nothing got stored for the non-sparse type");
	CHECK(static_cast<int32>(Storage.GetNumElementsOfType(NonSparseType)) == 0);
	INFO("No element is reported for the first entity");
	CHECK_FALSE(Storage.GetElementDataForEntity(EntityHandles[0], NonSparseType).IsValid());
}

//-----------------------------------------------------------------------------
// FSparseElements_Storage_IteratorViewInvalidAfterRemoval
//-----------------------------------------------------------------------------
/**
 * An iterator whose element was removed stays valid and hands out an invalid view.
 * Covers an iterator incremented past its removed element, onto the next element and to exhaustion.
 */
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::SparseElements::Storage::IteratorViewInvalidAfterRemoval", "[Mass][SparseElements]")
{
	using SparseStorage::MakeIndexHandle;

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
	INFO("The iterator starts on an element");
	// REQUIRE: the line below reads the iterator's position
	REQUIRE(bool(LowIt));
	INFO("The iterator starts on the lowest element's entity index");
	CHECK(LowIt.GetEntityIndex() == LowIndex);

	INFO("Removing the lower element succeeds");
	CHECK(Storage.RemoveElementFromEntity(MakeIndexHandle(LowIndex), ElementType));
	INFO("The iterator stays valid when its element is removed");
	CHECK(bool(LowIt));
	{
		FReArmedEnsureScope EnsureScope(EnsureMessageContains(TEXT("no element at the iterator's position")));
		INFO("The view of a removed element is invalid");
		CHECK_FALSE(LowIt.GetElementView().IsValid());
		INFO("The removed element is reported once");
		CHECK(EnsureScope.GetCount() == 1);
	}
	FSparseElementIterator NextIt = LowIt;
	++NextIt;
	INFO("An iterator incremented past its removed element finds an element");
	// REQUIRE: the line below reads the iterator's position
	REQUIRE(bool(NextIt));
	INFO("The incremented iterator is on the neighbor's entity index");
	CHECK(NextIt.GetEntityIndex() == NeighborIndex);

	FSparseElementIterator HighIt = Storage.CreateElementIterator(ElementType);
	++HighIt;
	INFO("A new iterator advanced past the neighbor finds the highest element");
	// REQUIRE: the line below reads the iterator's position
	REQUIRE(bool(HighIt));
	INFO("The advanced iterator is on the highest element's entity index");
	CHECK(HighIt.GetEntityIndex() == HighIndex);

	INFO("Removing the highest element succeeds");
	CHECK(Storage.RemoveElementFromEntity(MakeIndexHandle(HighIndex), ElementType));
	++HighIt;
	INFO("An iterator incremented past its removed element, the last one, is exhausted");
	CHECK_FALSE(bool(HighIt));
	{
		FReArmedEnsureScope EnsureScope(EnsureMessageContains(TEXT("the iterator is exhausted or default-constructed")));
		INFO("The view through an exhausted iterator is invalid");
		CHECK_FALSE(HighIt.GetElementView().IsValid());
		INFO("The exhausted iterator is reported once");
		CHECK(EnsureScope.GetCount() == 1);
	}
}

//-----------------------------------------------------------------------------
// FSparseElements_Storage_IteratorRemoveWhileIterating
//-----------------------------------------------------------------------------
/**
 * Removing each element as the iterator visits it leaves the iterator able to reach every remaining element.
 * Covers a run of uninitialized chunks between elements, and an exhausted iterator after the pool grew past the end it reached.
 */
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::SparseElements::Storage::IteratorRemoveWhileIterating", "[Mass][SparseElements]")
{
	using SparseStorage::MakeIndexHandle;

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
		INFO("The iterator visits no more elements than were added");
		// REQUIRE: the line below indexes Indices
		REQUIRE(NumVisited < static_cast<int32>(UE_ARRAY_COUNT(Indices)));
		INFO("Elements are visited in entity index order");
		CHECK(It.GetEntityIndex() == Indices[NumVisited]);
		++NumVisited;
		INFO("Removing the element under the iterator succeeds");
		CHECK(Storage.RemoveElementFromEntity(MakeIndexHandle(It.GetEntityIndex()), ElementType));
	}
	INFO("Every element was visited although each visit removed the iterator's element");
	CHECK(NumVisited == static_cast<int32>(UE_ARRAY_COUNT(Indices)));
	INFO("Every visited element was removed");
	CHECK(static_cast<int32>(Storage.GetNumElementsOfType(ElementType)) == 0);

	Storage.AddElementToEntity<FTestFragment_SparseInt>(MakeIndexHandle(80 * ElementsPerChunk + 3));
	++It;
	INFO("An exhausted iterator stays exhausted after the pool grew");
	CHECK_FALSE(bool(It));
}

//-----------------------------------------------------------------------------
// FSparseElements_Storage_IteratorScansMultiWordChunks
//-----------------------------------------------------------------------------
/**
 * The iterator finds every element of chunks whose occupation mask spans several words.
 * Covers elements on both sides of each word boundary and of the chunk boundary, and elements removed ahead of the iterator.
 */
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::SparseElements::Storage::IteratorScansMultiWordChunks", "[Mass][SparseElements]")
{
	using SparseStorage::MakeIndexHandle;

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
		INFO("The iterator visits no more elements than were added");
		// REQUIRE: the line below indexes Indices
		REQUIRE(NumVisited < static_cast<int32>(UE_ARRAY_COUNT(Indices)));
		INFO("Elements are visited in entity index order");
		CHECK(It.GetEntityIndex() == Indices[NumVisited]);
		++NumVisited;
	}
	INFO("Every element was visited");
	CHECK(NumVisited == static_cast<int32>(UE_ARRAY_COUNT(Indices)));

	FSparseElementIterator It = Storage.CreateElementIterator(ElementType);
	INFO("Removing the last element of the first word succeeds");
	CHECK(Storage.RemoveElementFromEntity(MakeIndexHandle(31), ElementType));
	INFO("Removing the first element of the second word succeeds");
	CHECK(Storage.RemoveElementFromEntity(MakeIndexHandle(32), ElementType));
	++It;
	INFO("The iterator finds an element past the removed ones");
	// REQUIRE: the line below reads the iterator's position
	REQUIRE(bool(It));
	INFO("The iterator skips the removed elements");
	CHECK(It.GetEntityIndex() == 63);

	// 10 is behind the iterator's position, 100 in the iterator's chunk, the last one in a chunk the pool does not hold yet
	Storage.AddElementToEntity<FTestFragment_SparseInt>(MakeIndexHandle(10));
	Storage.AddElementToEntity<FTestFragment_SparseInt>(MakeIndexHandle(100));
	Storage.AddElementToEntity<FTestFragment_SparseInt>(MakeIndexHandle(3 * ElementsPerChunk + 5));
	const int32 Remaining[] = { 64, 100, 127, 128, 255, 3 * ElementsPerChunk + 5 };
	int32 NumRemainingVisited = 0;
	for (++It; It; ++It)
	{
		INFO("The iterator visits no more elements than lie past its position");
		// REQUIRE: the line below indexes Remaining
		REQUIRE(NumRemainingVisited < static_cast<int32>(UE_ARRAY_COUNT(Remaining)));
		INFO("Elements past the iterator's position are visited in entity index order, the ones added during iteration included");
		CHECK(It.GetEntityIndex() == Remaining[NumRemainingVisited]);
		++NumRemainingVisited;
	}
	INFO("Every element past the iterator's position was visited");
	CHECK(NumRemainingVisited == static_cast<int32>(UE_ARRAY_COUNT(Remaining)));
}

#if WITH_MASSENTITY_DEBUG
//-----------------------------------------------------------------------------
// FSparseElements_Storage_ChunkAlignment
//-----------------------------------------------------------------------------
/**
 * Chunk memory has to honour the element type's alignment, not FMemory::Malloc's default.
 * The alignment check on the returned memory is best-effort: allocators often align a block past what was asked.
 * The assertion that decides is on the alignment the chunk records when it allocates, which exists only with WITH_MASSENTITY_DEBUG.
 */
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::SparseElements::Storage::ChunkAlignment", "[Mass][SparseElements]")
{
	using SparseStorage::MakeIndexHandle;

	constexpr int32 ElementsPerChunk = 32;
	constexpr int32 NumChunks = 8;
	const UScriptStruct* ElementType = FTestFragment_SparseOverAligned::StaticStruct();
	const int32 ElementAlignment = ElementType->GetMinAlignment();
	INFO("The test type's alignment exceeds what a default-aligned allocation guarantees");
	CHECK(ElementAlignment >= 32);
	INFO("The test type's size keeps the chunk size off a power of two");
	CHECK(ElementType->GetStructureSize() * ElementsPerChunk == 3072);

	FSparseElementsStorage Storage;
	FSparseElementsStorage::FTypeConfig Config(ElementType);
	INFO("Requested chunk size is used verbatim");
	CHECK(static_cast<int32>(Config.SetElementsPerChunk(ElementsPerChunk)) == ElementsPerChunk);
	Storage.ConfigureType(ElementType, Config);

	// one allocation per chunk, so several allocations get sampled
	// element 0 sits on a chunk's base pointer, element 1 one stride along, so both catch a misaligned base
	for (int32 ChunkIndex = 0; ChunkIndex < NumChunks; ++ChunkIndex)
	{
		for (int32 ElementIndex = 0; ElementIndex < 2; ++ElementIndex)
		{
			const FStructView View = Storage.AddElementToEntity(MakeIndexHandle(ChunkIndex * ElementsPerChunk + ElementIndex), ElementType);
			INFO("View of added over-aligned element is valid");
			CHECK(View.IsValid());
			INFO("Over-aligned element's memory honours the type's alignment");
			CHECK(IsAligned(View.GetMemory(), ElementAlignment));
		}
	}
	const FSparseElementsStorage::FDebugPoolLayout Layout = Storage.DebugGetPoolLayout(ElementType);
	INFO("Every sampled chunk got its own allocation");
	CHECK(Layout.NumAllocatedChunks == NumChunks);
	INFO("Every chunk allocation requested the element type's alignment");
	CHECK(Layout.ChunkMallocAlignment == ElementAlignment);
}
#endif // WITH_MASSENTITY_DEBUG

} // namespace UE::Mass::LLT

UE_ENABLE_OPTIMIZATION_SHIP
