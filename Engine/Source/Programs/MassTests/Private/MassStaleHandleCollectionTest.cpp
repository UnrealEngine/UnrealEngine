// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassEntityLLTFixture.h"
#include "MassEntityLLTTypes.h"
#include "Mass/ArchetypeTypes.h"
#include "Mass/EntityManager.h"

#include "TestHarness.h"

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::LLT
{

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ArchetypeEntityCollection::Create::SingleEntityStaleHandles", "[Mass][Entity]")
{
	REQUIRE(EntityManager);

	const FMassEntityHandle ValidHandle = EntityManager->CreateEntity(FloatsArchetype);
	const FMassEntityHandle ForeignHandle = EntityManager->CreateEntity(IntsArchetype);
	FMassEntityHandle StaleHandle = EntityManager->CreateEntity(FloatsArchetype);
	EntityManager->DestroyEntity(StaleHandle);

	const FMassArchetypeEntityCollection ValidCollection(FloatsArchetype, ValidHandle);
	INFO("A resident entity produces a single range");
	REQUIRE(ValidCollection.GetRanges().Num() == 1);
	INFO("The single range covers exactly one entity");
	CHECK(ValidCollection.GetRanges()[0].Length == 1);

	const FMassArchetypeEntityCollection StaleCollection(FloatsArchetype, StaleHandle);
	INFO("A destroyed entity's handle produces no ranges");
	CHECK(StaleCollection.GetRanges().Num() == 0);

	const FMassArchetypeEntityCollection ForeignCollection(FloatsArchetype, ForeignHandle);
	INFO("A handle resident in a different archetype produces no ranges");
	CHECK(ForeignCollection.GetRanges().Num() == 0);

	const FMassArchetypeEntityCollection InvalidHandleCollection(FloatsArchetype, FMassEntityHandle());
	INFO("An invalid handle produces no ranges");
	CHECK(InvalidHandleCollection.GetRanges().Num() == 0);

	const FMassEntityHandle SingleElementArray[] = { StaleHandle };
	const FMassArchetypeEntityCollection SingleElementCollection(FloatsArchetype, SingleElementArray, FMassArchetypeEntityCollection::NoDuplicates);
	INFO("The single-element array constructor drops a handle no longer in the archetype");
	CHECK(SingleElementCollection.GetRanges().Num() == 0);

	const FMassEntityHandle MultiElementArray[] = { StaleHandle, ForeignHandle };
	const FMassArchetypeEntityCollection MultiElementCollection(FloatsArchetype, MultiElementArray, FMassArchetypeEntityCollection::NoDuplicates);
	INFO("The multi-element path drops an input none of whose handles are in the archetype");
	CHECK(MultiElementCollection.GetRanges().Num() == 0);
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ArchetypeEntityCollection::Create::SingleEntityArchetypeHandleMove", "[Mass][Entity]")
{
	REQUIRE(EntityManager);

	const FMassEntityHandle ValidHandle = EntityManager->CreateEntity(FloatsArchetype);

	FMassArchetypeHandle ArchetypeToConsume = FloatsArchetype;
	const FMassArchetypeEntityCollection Collection(MoveTemp(ArchetypeToConsume), ValidHandle);
	INFO("The range is derived before the archetype handle is consumed");
	REQUIRE(Collection.GetRanges().Num() == 1);
	// zero SubchunkStart confirms the range was derived from InArchetype before MoveTemp emptied it
	INFO("The range addresses the entity's archetype-internal position, not its handle index");
	CHECK(Collection.GetRanges()[0].SubchunkStart == 0);
	INFO("The single range covers exactly one entity");
	CHECK(Collection.GetRanges()[0].Length == 1);
	INFO("The consumed archetype handle ends up stored in the collection");
	CHECK(Collection.GetArchetype() == FloatsArchetype);
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ArchetypeEntityCollection::Create::SingleReservedEntityWithoutArchetype", "[Mass][Entity]")
{
	REQUIRE(EntityManager);

	const FMassEntityHandle ReservedHandle = EntityManager->ReserveEntity();
	const FMassArchetypeHandle NoArchetype;

	const FMassArchetypeEntityCollection Collection(NoArchetype, ReservedHandle);
	INFO("A valid handle with no archetype still produces a range");
	REQUIRE(Collection.GetRanges().Num() == 1);
	INFO("The archetype-less range sits in the first chunk");
	CHECK(Collection.GetRanges()[0].ChunkIndex == 0);
	INFO("The archetype-less range addresses the entity by its handle index");
	CHECK(Collection.GetRanges()[0].SubchunkStart == ReservedHandle.Index);
	INFO("The archetype-less range covers exactly one entity");
	CHECK(Collection.GetRanges()[0].Length == 1);
}

} // namespace UE::Mass::LLT

UE_ENABLE_OPTIMIZATION_SHIP
