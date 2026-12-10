// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AITestsCommon.h"
#include "Mass/ArchetypeCompositionTypes.h"
#include "Mass/EntityManager.h"
#include "Mass/ObserverManager.h"
#include "MassEntityTestTypes.h"

#define LOCTEXT_NAMESPACE "MassTest"

UE_DISABLE_OPTIMIZATION_SHIP

namespace FMassEntityHandleValidationTest
{

/**
 * Test base handing out observer processors that only count how many entities they were invoked for.
 * The query matches FTestFragment_Float
 * so the observers fire for entities of FloatsArchetype regardless of which element type they are registered against.
 */
struct FObserverCountingTestBase : FEntityTestBase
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
		UMassTestProcessorBase* Observer = NewTestProcessor<UMassTestProcessorBase>(EntityManager);
		Observer->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadOnly);
		Observer->ForEachEntityChunkExecutionFunction = [CounterPtr = &Counter](FMassExecutionContext& Context)
		{
			*CounterPtr += Context.GetNumEntities();
		};
		EntityManager->GetObserverManager().AddObserverInstance(ElementType, Operation, Observer);
	}
};

struct FEntityValidation_SwapTagsNoOp : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		const FMassEntityHandle Entity = EntityManager->CreateEntity(FloatsArchetype);
		EntityManager->AddTagToEntity(Entity, FTestTag_B::StaticStruct());
		const FMassArchetypeHandle ArchetypeBefore = EntityManager->GetArchetypeForEntity(Entity);

		// the entity lacks TagA and already has TagB, so the swap must be a no-op rather than a same-archetype move
		EntityManager->SwapTagsForEntity(Entity, FTestTag_A::StaticStruct(), FTestTag_B::StaticStruct());

		AITEST_TRUE("Entity is expected to remain active after a no-op tag swap", EntityManager->IsEntityActive(Entity));
		AITEST_TRUE("A no-op tag swap is expected to leave the entity in its original archetype"
			, EntityManager->GetArchetypeForEntity(Entity) == ArchetypeBefore);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FEntityValidation_SwapTagsNoOp, "System.Mass.Entity.HandleValidation.SwapTagsNoOp");

struct FEntityValidation_ZeroSerialHandle : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		const FMassEntityHandle Entity = EntityManager->CreateEntity(FloatsArchetype);
		EntityManager->DestroyEntity(Entity);

		// FSingleThreadedEntityStorage zeroes a slot's serial number on release; a zero-serial handle
		// is IsSet()-false, and IsEntityValid must reject it too
		const FMassEntityHandle ZeroSerialHandle(Entity.Index, 0);
		AITEST_FALSE("FMassEntityHandle::IsSet is expected to reject a zero-serial handle", ZeroSerialHandle.IsSet());
		AITEST_FALSE("IsEntityValid is expected to agree with IsSet for a zero-serial handle", EntityManager->IsEntityValid(ZeroSerialHandle));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FEntityValidation_ZeroSerialHandle, "System.Mass.Entity.HandleValidation.ZeroSerialHandle");

struct FEntityValidation_StaleHandleFragmentAccess : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		const FMassEntityHandle Entity = EntityManager->CreateEntity(FloatsArchetype);
		const FMassEntityHandle StaleHandle = Entity;
		EntityManager->DestroyEntity(Entity);

		AITEST_NULL("A stale handle is expected to resolve to no fragment data"
			, EntityManager->GetFragmentDataPtr<FTestFragment_Float>(StaleHandle));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FEntityValidation_StaleHandleFragmentAccess, "System.Mass.Entity.HandleValidation.StaleHandleFragmentAccess");

struct FEntityValidation_StaleHandleRecycledSlot : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		const FMassEntityHandle StaleHandle = EntityManager->CreateEntity(FloatsArchetype);
		EntityManager->DestroyEntity(StaleHandle);

		// recycle the freed storage slot into a live entity; the bound guards against storage implementations
		// that do not hand freed indices back LIFO
		FMassEntityHandle RecycledEntity;
		constexpr int32 MaxAttempts = 64;
		for (int32 Attempt = 0; Attempt < MaxAttempts && RecycledEntity.Index != StaleHandle.Index; ++Attempt)
		{
			RecycledEntity = EntityManager->CreateEntity(FloatsArchetype);
		}
		AITEST_EQUAL("The freed storage slot is expected to get recycled into a new entity", RecycledEntity.Index, StaleHandle.Index);
		AITEST_NOT_EQUAL("The recycled slot is expected to carry a new serial number", RecycledEntity.SerialNumber, StaleHandle.SerialNumber);

		AITEST_NOT_NULL("The live entity occupying the recycled slot is expected to resolve to fragment data"
			, EntityManager->GetFragmentDataPtr<FTestFragment_Float>(RecycledEntity));
		// the stale handle shares its index with the live entity, so resolution must key off the serial number, not the index alone
		AITEST_NULL("A stale handle to a recycled slot is expected to resolve to no fragment data"
			, EntityManager->GetFragmentDataPtr<FTestFragment_Float>(StaleHandle));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FEntityValidation_StaleHandleRecycledSlot, "System.Mass.Entity.HandleValidation.StaleHandleRecycledSlot");

struct FEntityValidation_SwapTagsAbsentOldTag : FObserverCountingTestBase
{
	virtual bool InstantTest() override
	{
		ObserveRemove(FTestTag_A::StaticStruct());
		ObserveAdd(FTestTag_B::StaticStruct());

		const FMassEntityHandle Entity = EntityManager->CreateEntity(FloatsArchetype);

		// the entity has neither tag, so only the addition is a real composition change
		EntityManager->SwapTagsForEntity(Entity, FTestTag_A::StaticStruct(), FTestTag_B::StaticStruct());

		AITEST_TRUE("Swapping in a tag the entity lacks is expected to add it", EntityManager->DoesEntityHaveElement<FTestTag_B>(Entity));
		AITEST_EQUAL("Swapping out a tag the entity never had is expected to notify no removal", RemoveNotificationCount, 0);
		AITEST_EQUAL("The added tag is expected to be notified once", AddNotificationCount, 1);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FEntityValidation_SwapTagsAbsentOldTag, "System.Mass.Entity.HandleValidation.SwapTagsAbsentOldTag");

struct FEntityValidation_SwapTagsPresentNewTag : FObserverCountingTestBase
{
	virtual bool InstantTest() override
	{
		ObserveRemove(FTestTag_A::StaticStruct());
		ObserveAdd(FTestTag_B::StaticStruct());

		const FMassEntityHandle Entity = EntityManager->CreateEntity(FloatsArchetype);
		EntityManager->AddTagToEntity(Entity, FTestTag_A::StaticStruct());
		EntityManager->AddTagToEntity(Entity, FTestTag_B::StaticStruct());
		AddNotificationCount = 0;

		// the entity has both tags, so only the removal is a real composition change
		EntityManager->SwapTagsForEntity(Entity, FTestTag_A::StaticStruct(), FTestTag_B::StaticStruct());

		AITEST_FALSE("Swapping out a tag the entity has is expected to remove it", EntityManager->DoesEntityHaveElement<FTestTag_A>(Entity));
		AITEST_TRUE("The already-present tag is expected to stay", EntityManager->DoesEntityHaveElement<FTestTag_B>(Entity));
		AITEST_EQUAL("The removed tag is expected to be notified once", RemoveNotificationCount, 1);
		AITEST_EQUAL("Swapping in a tag the entity already has is expected to notify no addition", AddNotificationCount, 0);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FEntityValidation_SwapTagsPresentNewTag, "System.Mass.Entity.HandleValidation.SwapTagsPresentNewTag");

struct FEntityValidation_SparseOnlyCompositionAdd : FObserverCountingTestBase
{
	virtual bool InstantTest() override
	{
		ObserveAdd(FTestFragment_SparseInt::StaticStruct());

		const FMassEntityHandle Entity = EntityManager->CreateEntity(FloatsArchetype);
		const FMassArchetypeHandle ArchetypeBefore = EntityManager->GetArchetypeForEntity(Entity);

		// sparse elements live outside archetypes, so a sparse-only descriptor drives no archetype change
		const FMassElementBitSet SparseElement(FTestFragment_SparseInt::StaticStruct());
		FMassArchetypeCompositionDescriptor Descriptor(SparseElement);
		EntityManager->AddCompositionToEntity_GetDelta(Entity, Descriptor);

		AITEST_TRUE("A sparse-only descriptor is expected to land the element on the entity"
			, EntityManager->DoesEntityHaveElement<FTestFragment_SparseInt>(Entity));
		AITEST_TRUE("A sparse-only descriptor is expected to leave the entity in its original archetype"
			, EntityManager->GetArchetypeForEntity(Entity) == ArchetypeBefore);
		AITEST_EQUAL("The sparse element is expected to be notified once", AddNotificationCount, 1);
		AITEST_TRUE("The returned delta is expected to report the sparse element as applied"
			, Descriptor.GetElementsBitSet().IsEquivalent(SparseElement));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FEntityValidation_SparseOnlyCompositionAdd, "System.Mass.Entity.HandleValidation.SparseOnlyCompositionAdd");

struct FEntityValidation_MixedCompositionAddAndRemove : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		const FMassEntityHandle Entity = EntityManager->CreateEntity(FloatsArchetype);

		FMassElementBitSet ElementsToAdd(FTestFragment_Int::StaticStruct());
		ElementsToAdd.Add(FTestFragment_SparseInt::StaticStruct());
		FMassArchetypeCompositionDescriptor AddDescriptor(ElementsToAdd);
		EntityManager->AddCompositionToEntity_GetDelta(Entity, AddDescriptor);

		AITEST_TRUE("The out-delta is expected to report exactly the applied elements"
			, AddDescriptor.GetElementsBitSet().IsEquivalent(ElementsToAdd));
		AITEST_EQUAL("The regular half of the descriptor is expected to drive the archetype change"
			, EntityManager->GetArchetypeForEntity(Entity), FloatsIntsArchetype);
		AITEST_TRUE("The sparse half of the descriptor is expected to land on the entity"
			, EntityManager->DoesEntityHaveElement<FTestFragment_SparseInt>(Entity));

		EntityManager->RemoveCompositionFromEntity(Entity, FMassArchetypeCompositionDescriptor(ElementsToAdd));

		AITEST_EQUAL("Removing the regular half is expected to take the entity back to its original archetype"
			, EntityManager->GetArchetypeForEntity(Entity), FloatsArchetype);
		AITEST_FALSE("Removing the sparse half is expected to take the element off the entity"
			, EntityManager->DoesEntityHaveElement<FTestFragment_SparseInt>(Entity));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FEntityValidation_MixedCompositionAddAndRemove, "System.Mass.Entity.HandleValidation.MixedCompositionAddAndRemove");

struct FEntityValidation_StaleHandleSharedFragmentAccess : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		const FMassEntityHandle Entity = EntityManager->CreateEntity(FloatsArchetype);

		const FTestSharedFragment_Int SharedFragmentInstance(42);
		EntityManager->AddSharedFragmentToEntity(Entity, EntityManager->GetOrCreateSharedFragment(SharedFragmentInstance));
		const FTestConstSharedFragment_Int ConstSharedFragmentInstance(42);
		EntityManager->AddConstSharedFragmentToEntity(Entity, EntityManager->GetOrCreateConstSharedFragment(ConstSharedFragmentInstance));

		AITEST_TRUE("A live entity is expected to resolve to a fragment view"
			, EntityManager->GetFragmentDataStruct(Entity, FTestFragment_Float::StaticStruct()).IsValid());
		AITEST_NOT_NULL("A live entity is expected to resolve to its shared fragment"
			, EntityManager->GetSharedFragmentDataPtr<FTestSharedFragment_Int>(Entity));
		AITEST_NOT_NULL("A live entity is expected to resolve to its const shared fragment"
			, EntityManager->GetConstSharedFragmentDataPtr<FTestConstSharedFragment_Int>(Entity));

		const FMassEntityHandle StaleHandle = Entity;
		EntityManager->DestroyEntity(Entity);

		AITEST_FALSE("A stale handle is expected to resolve to no fragment view"
			, EntityManager->GetFragmentDataStruct(StaleHandle, FTestFragment_Float::StaticStruct()).IsValid());
		AITEST_NULL("A stale handle is expected to resolve to no shared fragment"
			, EntityManager->GetSharedFragmentDataPtr<FTestSharedFragment_Int>(StaleHandle));
		AITEST_NULL("A stale handle is expected to resolve to no const shared fragment"
			, EntityManager->GetConstSharedFragmentDataPtr<FTestConstSharedFragment_Int>(StaleHandle));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FEntityValidation_StaleHandleSharedFragmentAccess, "System.Mass.Entity.HandleValidation.StaleHandleSharedFragmentAccess");

struct FEntityValidation_ReservedHandleFragmentAccess : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		const FMassEntityHandle ReservedEntity = EntityManager->ReserveEntity();

		AITEST_TRUE("A reserved handle is expected to be valid", EntityManager->IsEntityValid(ReservedEntity));
		AITEST_FALSE("A reserved entity is expected to not be active", EntityManager->IsEntityActive(ReservedEntity));
		// a reserved entity has no archetype, so the non-checked accessors must report "no data" rather than dereference
		AITEST_NULL("A reserved handle is expected to resolve to no fragment data"
			, EntityManager->GetFragmentDataPtr<FTestFragment_Float>(ReservedEntity));
		AITEST_FALSE("A reserved handle is expected to resolve to no fragment view"
			, EntityManager->GetFragmentDataStruct(ReservedEntity, FTestFragment_Float::StaticStruct()).IsValid());
		AITEST_NULL("A reserved handle is expected to resolve to no shared fragment"
			, EntityManager->GetSharedFragmentDataPtr<FTestSharedFragment_Int>(ReservedEntity));
		AITEST_NULL("A reserved handle is expected to resolve to no const shared fragment"
			, EntityManager->GetConstSharedFragmentDataPtr<FTestConstSharedFragment_Int>(ReservedEntity));

		EntityManager->ReleaseReservedEntity(ReservedEntity);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FEntityValidation_ReservedHandleFragmentAccess, "System.Mass.Entity.HandleValidation.ReservedHandleFragmentAccess");

struct FEntityValidation_RepeatSparseCompositionAdd : FObserverCountingTestBase
{
	virtual bool InstantTest() override
	{
		ObserveAdd(FTestFragment_SparseInt::StaticStruct());

		const FMassEntityHandle Entity = EntityManager->CreateEntity(FloatsArchetype);
		const FMassElementBitSet SparseElement(FTestFragment_SparseInt::StaticStruct());

		FMassArchetypeCompositionDescriptor FirstDescriptor(SparseElement);
		EntityManager->AddCompositionToEntity_GetDelta(Entity, FirstDescriptor);
		AITEST_EQUAL("The first sparse add is expected to be notified once", AddNotificationCount, 1);

		// the entity already has the sparse element, so the repeat add must not re-notify or report a delta
		FMassArchetypeCompositionDescriptor RepeatDescriptor(SparseElement);
		EntityManager->AddCompositionToEntity_GetDelta(Entity, RepeatDescriptor);

		AITEST_EQUAL("A repeated sparse add is expected to notify no addition", AddNotificationCount, 1);
		AITEST_TRUE("A repeated sparse add is expected to report an empty delta", RepeatDescriptor.IsEmpty());
		AITEST_TRUE("The sparse element is expected to remain on the entity"
			, EntityManager->DoesEntityHaveElement<FTestFragment_SparseInt>(Entity));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FEntityValidation_RepeatSparseCompositionAdd, "System.Mass.Entity.HandleValidation.RepeatSparseCompositionAdd");

struct FEntityValidation_BatchSetValuesOnReservedEntities : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		MASS_SCOPED_ENSURE_TEST("no fragment storage to write to", 1);

		const FMassEntityHandle ReservedEntity = EntityManager->ReserveEntity();

		// a collection built from a reserved entity carries no archetype, so the batch write must refuse it loudly
		const FMassArchetypeEntityCollection Collection(FMassArchetypeHandle(), MakeArrayView(&ReservedEntity, 1)
			, FMassArchetypeEntityCollection::NoDuplicates);
		const TArray<FInstancedStruct> FragmentInstances = { FInstancedStruct::Make(FTestFragment_Float(1.f)) };
		EntityManager->BatchSetEntityFragmentValues(Collection, FragmentInstances);

		EntityManager->ReleaseReservedEntity(ReservedEntity);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FEntityValidation_BatchSetValuesOnReservedEntities, "System.Mass.Entity.HandleValidation.BatchSetValuesOnReservedEntities");

struct FEntityValidation_ArchetypelessZeroLengthRange : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		MASS_SCOPED_ENSURE_TEST("Length must be positive here", 1);

		const FMassEntityHandle ReservedEntity = EntityManager->ReserveEntity();

		// zero-length ranges are resolvable only against a chunk, which archetype-less collections do not have
		FMassArchetypeEntityCollection::FEntityRangeArray Ranges;
		FMassArchetypeEntityCollection::FArchetypeEntityRange& Range = Ranges.AddDefaulted_GetRef();
		Range.SubchunkStart = ReservedEntity.Index;
		Range.Length = 0;
		EntityManager->BatchDestroyEntityChunks(FMassArchetypeEntityCollection(FMassArchetypeHandle(), MoveTemp(Ranges)));

		// the zero-length range yielded no handles, so the reserved entity is still live
		AITEST_TRUE("The reserved entity is expected to survive a zero-length-range destroy"
			, EntityManager->IsEntityValid(ReservedEntity));
		EntityManager->ReleaseReservedEntity(ReservedEntity);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FEntityValidation_ArchetypelessZeroLengthRange, "System.Mass.Entity.HandleValidation.ArchetypelessZeroLengthRange");

struct FEntityValidation_BatchRemoveToEmptyComposition : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		TArray<FMassEntityHandle> Entities;
		EntityManager->BatchCreateEntities(FloatsArchetype, 4, Entities);

		// removing the sole fragment leaves an empty composition, which resolves to the empty archetype
		EntityManager->BatchRemoveElementFromEntities(Entities, FTestFragment_Float::StaticStruct());

		for (const FMassEntityHandle& Entity : Entities)
		{
			AITEST_EQUAL("An emptied composition is expected to resolve to the empty archetype"
				, EntityManager->GetArchetypeForEntity(Entity), EmptyArchetype);
		}
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FEntityValidation_BatchRemoveToEmptyComposition, "System.Mass.Entity.HandleValidation.BatchRemoveToEmptyComposition");

} // namespace FMassEntityHandleValidationTest

UE_ENABLE_OPTIMIZATION_SHIP

#undef LOCTEXT_NAMESPACE
