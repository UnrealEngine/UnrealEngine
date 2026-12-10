// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassEntityLLTFixture.h"
#include "MassEntityLLTProcessors.h"
#include "MassEntityLLTTypes.h"
#include "Mass/ArchetypeCompositionTypes.h"
#include "Mass/ArchetypeTypes.h"
#include "Mass/EntityManager.h"
#include "Mass/ExecutionContext.h"
#include "Mass/ObserverManager.h"
#include "StructUtils/InstancedStruct.h"

#include "TestHarness.h"
#include "Tests/EnsureScope.h"

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::LLT
{

namespace
{

/**
 * Fixture handing out observer processors that only count how many entities they were invoked for.
 * The query matches FTestFragment_Float,
 * so the observers fire for entities of FloatsArchetype regardless of which element type they are registered against.
 */
struct FHandleValidationObserverFixture : FMassLLTEntityFixture
{
	int32 AddNotificationCount = 0;
	int32 RemoveNotificationCount = 0;

	void ObserveAdd(TNotNull<const UScriptStruct*> ElementType)
	{
		Observe(ElementType, EMassObservedOperationFlags::AddElement, AddNotificationCount);
	}

	void ObserveRemove(TNotNull<const UScriptStruct*> ElementType)
	{
		Observe(ElementType, EMassObservedOperationFlags::RemoveElement, RemoveNotificationCount);
	}

private:
	void Observe(TNotNull<const UScriptStruct*> ElementType, const EMassObservedOperationFlags Operation, int32& Counter)
	{
		UMassLLTProcessorBase* Observer = NewTestProcessor<UMassLLTProcessorBase>(EntityManager);
		Observer->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadOnly);
		Observer->ForEachEntityChunkExecutionFunction = [CounterPtr = &Counter](FMassExecutionContext& Context)
		{
			*CounterPtr += Context.GetNumEntities();
		};
		EntityManager->GetObserverManager().AddObserverInstance(ElementType, Operation, Observer);
	}
};

} // namespace

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Entity::HandleValidation::SwapTagsNoOp", "[Mass][Entity]")
{
	REQUIRE(EntityManager);

	const FMassEntityHandle Entity = EntityManager->CreateEntity(FloatsArchetype);
	EntityManager->AddTagToEntity(Entity, FTestTag_B::StaticStruct());
	const FMassArchetypeHandle ArchetypeBefore = EntityManager->GetArchetypeForEntity(Entity);

	// the entity lacks TagA and already has TagB, so the swap must be a no-op rather than a same-archetype move
	EntityManager->SwapTagsForEntity(Entity, FTestTag_A::StaticStruct(), FTestTag_B::StaticStruct());

	INFO("Entity is expected to remain active after a no-op tag swap");
	CHECK(EntityManager->IsEntityActive(Entity));
	INFO("A no-op tag swap is expected to leave the entity in its original archetype");
	CHECK(EntityManager->GetArchetypeForEntity(Entity) == ArchetypeBefore);
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Entity::HandleValidation::ZeroSerialHandle", "[Mass][Entity]")
{
	REQUIRE(EntityManager);

	const FMassEntityHandle Entity = EntityManager->CreateEntity(FloatsArchetype);
	EntityManager->DestroyEntity(Entity);

	// FSingleThreadedEntityStorage zeroes a slot's serial number on release
	// a zero-serial handle is IsSet()-false, and IsEntityValid must reject it too
	const FMassEntityHandle ZeroSerialHandle(Entity.Index, 0);
	INFO("FMassEntityHandle::IsSet is expected to reject a zero-serial handle");
	CHECK_FALSE(ZeroSerialHandle.IsSet());
	INFO("IsEntityValid is expected to agree with IsSet for a zero-serial handle");
	CHECK_FALSE(EntityManager->IsEntityValid(ZeroSerialHandle));
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Entity::HandleValidation::StaleHandleFragmentAccess", "[Mass][Entity]")
{
	REQUIRE(EntityManager);

	const FMassEntityHandle Entity = EntityManager->CreateEntity(FloatsArchetype);
	const FMassEntityHandle StaleHandle = Entity;
	EntityManager->DestroyEntity(Entity);

	INFO("A stale handle is expected to resolve to no fragment data");
	CHECK(EntityManager->GetFragmentDataPtr<FTestFragment_Float>(StaleHandle) == nullptr);
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Entity::HandleValidation::StaleHandleRecycledSlot", "[Mass][Entity]")
{
	REQUIRE(EntityManager);

	const FMassEntityHandle StaleHandle = EntityManager->CreateEntity(FloatsArchetype);
	EntityManager->DestroyEntity(StaleHandle);

	// recycle the freed storage slot into a live entity
	// the bound guards against storage implementations that do not hand freed indices back LIFO
	FMassEntityHandle RecycledEntity;
	constexpr int32 MaxAttempts = 64;
	for (int32 Attempt = 0; Attempt < MaxAttempts && RecycledEntity.Index != StaleHandle.Index; ++Attempt)
	{
		RecycledEntity = EntityManager->CreateEntity(FloatsArchetype);
	}
	// every later assertion compares two handles sharing an index, so it is meaningless without the recycle
	INFO("The freed storage slot is expected to get recycled into a new entity");
	REQUIRE(RecycledEntity.Index == StaleHandle.Index);
	INFO("The recycled slot is expected to carry a new serial number");
	CHECK(RecycledEntity.SerialNumber != StaleHandle.SerialNumber);

	INFO("The live entity occupying the recycled slot is expected to resolve to fragment data");
	CHECK(EntityManager->GetFragmentDataPtr<FTestFragment_Float>(RecycledEntity) != nullptr);
	// the stale handle shares its index with the live entity, so resolution must key off the serial number, not the index alone
	INFO("A stale handle to a recycled slot is expected to resolve to no fragment data");
	CHECK(EntityManager->GetFragmentDataPtr<FTestFragment_Float>(StaleHandle) == nullptr);
}

TEST_CASE_METHOD(FHandleValidationObserverFixture, "Mass::Entity::HandleValidation::SwapTagsAbsentOldTag", "[Mass][Entity][Observer]")
{
	REQUIRE(EntityManager);

	ObserveRemove(FTestTag_A::StaticStruct());
	ObserveAdd(FTestTag_B::StaticStruct());

	const FMassEntityHandle Entity = EntityManager->CreateEntity(FloatsArchetype);

	// the entity has neither tag, so only the addition is a real composition change
	EntityManager->SwapTagsForEntity(Entity, FTestTag_A::StaticStruct(), FTestTag_B::StaticStruct());

	INFO("Swapping in a tag the entity lacks is expected to add it");
	CHECK(EntityManager->DoesEntityHaveElement<FTestTag_B>(Entity));
	INFO("Swapping out a tag the entity never had is expected to notify no removal");
	CHECK(RemoveNotificationCount == 0);
	INFO("The added tag is expected to be notified once");
	CHECK(AddNotificationCount == 1);
}

TEST_CASE_METHOD(FHandleValidationObserverFixture, "Mass::Entity::HandleValidation::SwapTagsPresentNewTag", "[Mass][Entity][Observer]")
{
	REQUIRE(EntityManager);

	ObserveRemove(FTestTag_A::StaticStruct());
	ObserveAdd(FTestTag_B::StaticStruct());

	const FMassEntityHandle Entity = EntityManager->CreateEntity(FloatsArchetype);
	EntityManager->AddTagToEntity(Entity, FTestTag_A::StaticStruct());
	EntityManager->AddTagToEntity(Entity, FTestTag_B::StaticStruct());
	AddNotificationCount = 0;

	// the entity has both tags, so only the removal is a real composition change
	EntityManager->SwapTagsForEntity(Entity, FTestTag_A::StaticStruct(), FTestTag_B::StaticStruct());

	INFO("Swapping out a tag the entity has is expected to remove it");
	CHECK_FALSE(EntityManager->DoesEntityHaveElement<FTestTag_A>(Entity));
	INFO("The already-present tag is expected to stay");
	CHECK(EntityManager->DoesEntityHaveElement<FTestTag_B>(Entity));
	INFO("The removed tag is expected to be notified once");
	CHECK(RemoveNotificationCount == 1);
	INFO("Swapping in a tag the entity already has is expected to notify no addition");
	CHECK(AddNotificationCount == 0);
}

TEST_CASE_METHOD(FHandleValidationObserverFixture, "Mass::Entity::HandleValidation::SparseOnlyCompositionAdd", "[Mass][Entity][Observer]")
{
	REQUIRE(EntityManager);

	ObserveAdd(FTestFragment_SparseInt::StaticStruct());

	const FMassEntityHandle Entity = EntityManager->CreateEntity(FloatsArchetype);
	const FMassArchetypeHandle ArchetypeBefore = EntityManager->GetArchetypeForEntity(Entity);

	// sparse elements live outside archetypes, so a sparse-only descriptor drives no archetype change
	const FMassElementBitSet SparseElement(FTestFragment_SparseInt::StaticStruct());
	FMassArchetypeCompositionDescriptor Descriptor(SparseElement);
	EntityManager->AddCompositionToEntity_GetDelta(Entity, Descriptor);

	INFO("A sparse-only descriptor is expected to land the element on the entity");
	CHECK(EntityManager->DoesEntityHaveElement<FTestFragment_SparseInt>(Entity));
	INFO("A sparse-only descriptor is expected to leave the entity in its original archetype");
	CHECK(EntityManager->GetArchetypeForEntity(Entity) == ArchetypeBefore);
	INFO("The sparse element is expected to be notified once");
	CHECK(AddNotificationCount == 1);
	INFO("The returned delta is expected to report the sparse element as applied");
	CHECK(Descriptor.GetElementsBitSet().IsEquivalent(SparseElement));
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Entity::HandleValidation::MixedCompositionAddAndRemove", "[Mass][Entity]")
{
	REQUIRE(EntityManager);

	const FMassEntityHandle Entity = EntityManager->CreateEntity(FloatsArchetype);

	FMassElementBitSet ElementsToAdd(FTestFragment_Int::StaticStruct());
	ElementsToAdd.Add(FTestFragment_SparseInt::StaticStruct());
	FMassArchetypeCompositionDescriptor AddDescriptor(ElementsToAdd);
	EntityManager->AddCompositionToEntity_GetDelta(Entity, AddDescriptor);

	INFO("The out-delta is expected to report exactly the applied elements");
	CHECK(AddDescriptor.GetElementsBitSet().IsEquivalent(ElementsToAdd));
	INFO("The regular half of the descriptor is expected to drive the archetype change");
	CHECK(EntityManager->GetArchetypeForEntity(Entity) == FloatsIntsArchetype);
	INFO("The sparse half of the descriptor is expected to land on the entity");
	CHECK(EntityManager->DoesEntityHaveElement<FTestFragment_SparseInt>(Entity));

	EntityManager->RemoveCompositionFromEntity(Entity, FMassArchetypeCompositionDescriptor(ElementsToAdd));

	INFO("Removing the regular half is expected to take the entity back to its original archetype");
	CHECK(EntityManager->GetArchetypeForEntity(Entity) == FloatsArchetype);
	INFO("Removing the sparse half is expected to take the element off the entity");
	CHECK_FALSE(EntityManager->DoesEntityHaveElement<FTestFragment_SparseInt>(Entity));
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Entity::HandleValidation::StaleHandleSharedFragmentAccess", "[Mass][Entity]")
{
	REQUIRE(EntityManager);

	const FMassEntityHandle Entity = EntityManager->CreateEntity(FloatsArchetype);

	const FTestSharedFragment_Int SharedFragmentInstance(42);
	EntityManager->AddSharedFragmentToEntity(Entity, EntityManager->GetOrCreateSharedFragment(SharedFragmentInstance));
	const FTestConstSharedFragment_Int ConstSharedFragmentInstance(42);
	EntityManager->AddConstSharedFragmentToEntity(Entity, EntityManager->GetOrCreateConstSharedFragment(ConstSharedFragmentInstance));

	// the live-entity lookups are what make the stale-handle nulls below mean "rejected" rather than "never attached"
	INFO("A live entity is expected to resolve to a fragment view");
	REQUIRE(EntityManager->GetFragmentDataStruct(Entity, FTestFragment_Float::StaticStruct()).IsValid());
	INFO("A live entity is expected to resolve to its shared fragment");
	REQUIRE(EntityManager->GetSharedFragmentDataPtr<FTestSharedFragment_Int>(Entity) != nullptr);
	INFO("A live entity is expected to resolve to its const shared fragment");
	REQUIRE(EntityManager->GetConstSharedFragmentDataPtr<FTestConstSharedFragment_Int>(Entity) != nullptr);

	const FMassEntityHandle StaleHandle = Entity;
	EntityManager->DestroyEntity(Entity);

	INFO("A stale handle is expected to resolve to no fragment view");
	CHECK_FALSE(EntityManager->GetFragmentDataStruct(StaleHandle, FTestFragment_Float::StaticStruct()).IsValid());
	INFO("A stale handle is expected to resolve to no shared fragment");
	CHECK(EntityManager->GetSharedFragmentDataPtr<FTestSharedFragment_Int>(StaleHandle) == nullptr);
	INFO("A stale handle is expected to resolve to no const shared fragment");
	CHECK(EntityManager->GetConstSharedFragmentDataPtr<FTestConstSharedFragment_Int>(StaleHandle) == nullptr);
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Entity::HandleValidation::ReservedHandleFragmentAccess", "[Mass][Entity]")
{
	REQUIRE(EntityManager);

	const FMassEntityHandle ReservedEntity = EntityManager->ReserveEntity();

	INFO("A reserved handle is expected to be valid");
	CHECK(EntityManager->IsEntityValid(ReservedEntity));
	INFO("A reserved entity is expected to not be active");
	CHECK_FALSE(EntityManager->IsEntityActive(ReservedEntity));
	// a reserved entity has no archetype, so the non-checked accessors must report "no data" rather than dereference
	INFO("A reserved handle is expected to resolve to no fragment data");
	CHECK(EntityManager->GetFragmentDataPtr<FTestFragment_Float>(ReservedEntity) == nullptr);
	INFO("A reserved handle is expected to resolve to no fragment view");
	CHECK_FALSE(EntityManager->GetFragmentDataStruct(ReservedEntity, FTestFragment_Float::StaticStruct()).IsValid());
	INFO("A reserved handle is expected to resolve to no shared fragment");
	CHECK(EntityManager->GetSharedFragmentDataPtr<FTestSharedFragment_Int>(ReservedEntity) == nullptr);
	INFO("A reserved handle is expected to resolve to no const shared fragment");
	CHECK(EntityManager->GetConstSharedFragmentDataPtr<FTestConstSharedFragment_Int>(ReservedEntity) == nullptr);

	EntityManager->ReleaseReservedEntity(ReservedEntity);
}

TEST_CASE_METHOD(FHandleValidationObserverFixture, "Mass::Entity::HandleValidation::RepeatSparseCompositionAdd", "[Mass][Entity][Observer]")
{
	REQUIRE(EntityManager);

	ObserveAdd(FTestFragment_SparseInt::StaticStruct());

	const FMassEntityHandle Entity = EntityManager->CreateEntity(FloatsArchetype);
	const FMassElementBitSet SparseElement(FTestFragment_SparseInt::StaticStruct());

	FMassArchetypeCompositionDescriptor FirstDescriptor(SparseElement);
	EntityManager->AddCompositionToEntity_GetDelta(Entity, FirstDescriptor);
	INFO("The first sparse add is expected to be notified once");
	CHECK(AddNotificationCount == 1);

	// the entity already has the sparse element, so the repeat add must not re-notify or report a delta
	FMassArchetypeCompositionDescriptor RepeatDescriptor(SparseElement);
	EntityManager->AddCompositionToEntity_GetDelta(Entity, RepeatDescriptor);

	INFO("A repeated sparse add is expected to notify no addition");
	CHECK(AddNotificationCount == 1);
	INFO("A repeated sparse add is expected to report an empty delta");
	CHECK(RepeatDescriptor.IsEmpty());
	INFO("The sparse element is expected to remain on the entity");
	CHECK(EntityManager->DoesEntityHaveElement<FTestFragment_SparseInt>(Entity));
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Entity::HandleValidation::BatchSetValuesOnReservedEntities", "[Mass][Entity]")
{
	REQUIRE(EntityManager);

	const FMassEntityHandle ReservedEntity = EntityManager->ReserveEntity();
	const FMassEntityHandle LiveEntity = EntityManager->CreateEntity(FloatsArchetype);

	// a collection built from a reserved entity carries no archetype, so the batch write must refuse it loudly
	// the live collection after it proves the refusal skips only the archetype-less collection
	const FMassArchetypeEntityCollection Collections[] = {
		FMassArchetypeEntityCollection(FMassArchetypeHandle(), MakeArrayView(&ReservedEntity, 1), FMassArchetypeEntityCollection::NoDuplicates),
		FMassArchetypeEntityCollection(FloatsArchetype, LiveEntity)
	};
	const TArray<FInstancedStruct> FragmentInstances = { FInstancedStruct::Make(FTestFragment_Float(1.f)) };
	{
		FReArmedEnsureScope EnsureScope(EnsureMessageContains(TEXT("no fragment storage to write to")));
		EntityManager->BatchSetEntityFragmentValues(Collections[0], FragmentInstances);
		INFO("The single-collection overload is expected to refuse the archetype-less collection once");
		CHECK(EnsureScope.GetCount() == 1);
	}
	{
		FReArmedEnsureScope EnsureScope(EnsureMessageContains(TEXT("no fragment storage to write to")));
		EntityManager->BatchSetEntityFragmentValues(MakeArrayView(Collections), FragmentInstances);
		INFO("The array overload is expected to refuse the archetype-less collection once");
		CHECK(EnsureScope.GetCount() == 1);
	}

	INFO("The reserved entity is expected to stay reserved");
	CHECK(EntityManager->IsEntityValid(ReservedEntity));
	INFO("The reserved entity is expected to stay unbuilt");
	CHECK_FALSE(EntityManager->IsEntityActive(ReservedEntity));
	const FTestFragment_Float* LiveFragment = EntityManager->GetFragmentDataPtr<FTestFragment_Float>(LiveEntity);
	INFO("The live entity is expected to resolve to fragment data");
	REQUIRE(LiveFragment != nullptr);
	INFO("The collection following the refused one is expected to still be written");
	CHECK(LiveFragment->Value == 1.f);

	EntityManager->ReleaseReservedEntity(ReservedEntity);
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Entity::HandleValidation::ArchetypelessZeroLengthRange", "[Mass][Entity]")
{
	REQUIRE(EntityManager);

	const FMassEntityHandle ReservedEntity = EntityManager->ReserveEntity();

	// zero-length ranges are resolvable only against a chunk, which archetype-less collections do not have
	FMassArchetypeEntityCollection::FEntityRangeArray Ranges;
	FMassArchetypeEntityCollection::FArchetypeEntityRange& Range = Ranges.AddDefaulted_GetRef();
	Range.SubchunkStart = ReservedEntity.Index;
	Range.Length = 0;
	{
		// the ensure does not early-out, the zero length simply yields no handles, so its count is the only proof the guard ran
		FReArmedEnsureScope EnsureScope(EnsureMessageContains(TEXT("Length must be positive here")));
		EntityManager->BatchDestroyEntityChunks(FMassArchetypeEntityCollection(FMassArchetypeHandle(), MoveTemp(Ranges)));
		INFO("The zero-length archetype-less range is expected to be reported once");
		CHECK(EnsureScope.GetCount() == 1);
	}

	INFO("The reserved entity is expected to survive a zero-length-range destroy");
	CHECK(EntityManager->IsEntityValid(ReservedEntity));
	EntityManager->ReleaseReservedEntity(ReservedEntity);
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Entity::HandleValidation::BatchRemoveToEmptyComposition", "[Mass][Entity]")
{
	REQUIRE(EntityManager);

	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(FloatsArchetype, 4, Entities);

	// removing the sole fragment leaves an empty composition, which resolves to the empty archetype
	EntityManager->BatchRemoveElementFromEntities(Entities, FTestFragment_Float::StaticStruct());

	for (const FMassEntityHandle& Entity : Entities)
	{
		INFO("An emptied composition is expected to resolve to the empty archetype");
		CHECK(EntityManager->GetArchetypeForEntity(Entity) == EmptyArchetype);
	}
}

} // namespace UE::Mass::LLT

UE_ENABLE_OPTIMIZATION_SHIP
