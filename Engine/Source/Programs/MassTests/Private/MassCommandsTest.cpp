// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassEntityLLTFixture.h"
#include "MassEntityLLTProcessors.h"
#include "MassEntityLLTTypes.h"

#include "Mass/EntityManager.h"
#include "Mass/Commands.h"
#include "Mass/ProcessingTypes.h"
#include "Mass/ArchetypeCompositionTypes.h"
#include "Mass/EntityView.h"
#include "Mass/ExecutionContext.h"
#include "Mass/ObserverManager.h"
#include "Algo/RandomShuffle.h"
#include "StructUtils/SharedStruct.h"
#include "Tests/EnsureScope.h"

#include "TestHarness.h"
#include "TestMacros/Assertions.h"


UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::LLT
{

#if WITH_MASSENTITY_DEBUG

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Commands::FragmentInstanceList", "[Mass][Commands][Debug]")
{
	const int32 Count = 5;
	TArray<FMassEntityHandle> IntEntities;
	TArray<FMassEntityHandle> FloatEntities;
	EntityManager->BatchCreateEntities(IntsArchetype, Count, IntEntities);
	EntityManager->BatchCreateEntities(FloatsArchetype, Count, FloatEntities);

	for (int32 Index = 0; Index < Count; ++Index)
	{
		EntityManager->Defer().PushCommand<FMassCommandAddFragmentInstances>(IntEntities[Index], FTestFragment_Int(Index), FTestFragment_Float(static_cast<float>(Index)));
		EntityManager->Defer().PushCommand<FMassCommandAddFragmentInstances>(FloatEntities[Index], FTestFragment_Int(Index), FTestFragment_Float(static_cast<float>(Index)));
	}

	EntityManager->FlushCommands();

	auto TestEntities = [this](const TArray<FMassEntityHandle>& Entities)
	{
		// all entities should have ended up in the same archetype, FloatsIntsArchetype
		for (int32 Index = 0; Index < Entities.Num(); ++Index)
		{
			INFO("All entities should have ended up in the same archetype");
			CHECK(EntityManager->GetArchetypeForEntity(Entities[Index]) == FloatsIntsArchetype);

			FMassEntityView View(FloatsIntsArchetype, Entities[Index]);
			INFO("Should have predicted values");
			CHECK(View.GetFragmentData<FTestFragment_Int>().Value == Index);
			INFO("Should have predicted values");
			CHECK(View.GetFragmentData<FTestFragment_Float>().Value == static_cast<float>(Index));
		}
	};

	TestEntities(IntEntities);
	TestEntities(FloatEntities);
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Commands::MemoryManagement", "[Mass][Commands][Debug]")
{
	const UScriptStruct* ArrayFragmentTypes[] = {
		FTestFragment_Array::StaticStruct(),
		FTestFragment_Int::StaticStruct()
	};
	const FMassArchetypeHandle ArrayArchetype = EntityManager->CreateArchetype(MakeArrayView(ArrayFragmentTypes, 1));
	const FMassArchetypeHandle ArrayIntArchetype = EntityManager->CreateArchetype(MakeArrayView(ArrayFragmentTypes, 2));
	const int32 EntitiesPerChunk = EntityManager->DebugGetArchetypeEntitiesCountPerChunk(ArrayArchetype);
	const int32 Count = static_cast<int32>(static_cast<float>(EntitiesPerChunk) * 2.5f);

	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(ArrayArchetype, Count, Entities);

	INFO("All entities created should be in ArrayArchetype");
	CHECK(EntityManager->DebugGetArchetypeEntitiesCount(ArrayArchetype) == Entities.Num());

	TArray<int32> EntitiesWithArray;
	for (int32 EntityIndex = 0; EntityIndex < Count; ++EntityIndex)
	{
		if (FMath::FRand() < 0.2)
		{
			FTestFragment_Array A;
			A.Value.Add(EntityIndex);
			EntityManager->Defer().PushCommand<FMassCommandAddFragmentInstances>(Entities[EntityIndex], A);
			EntityManager->Defer().AddFragment<FTestFragment_Int>(Entities[EntityIndex]);
			EntitiesWithArray.Add(EntityIndex);
		}
	}

	EntityManager->FlushCommands();

	for (int32 EntityIndex : EntitiesWithArray)
	{
		FMassEntityView View(ArrayIntArchetype, Entities[EntityIndex]);
		INFO("Should have predicted values");
		CHECK(View.GetFragmentData<FTestFragment_Array>().Value.Num() == 1);
		INFO("Should have predicted values");
		CHECK(View.GetFragmentData<FTestFragment_Array>().Value[0] == EntityIndex);
	}

	// now move things around by adding yet another fragment. That will force moving of some array-hosting fragments
	for (int32 EntityIndex = 0; EntityIndex < Count; ++EntityIndex)
	{
		if (FMath::FRand() < 0.5)
		{
			EntityManager->Defer().AddFragment<FTestFragment_Float>(Entities[EntityIndex]);
		}
	}

	EntityManager->FlushCommands();

	for (int32 EntityIndex : EntitiesWithArray)
	{
		FMassEntityView View(*EntityManager, Entities[EntityIndex]);
		INFO("Potentially moved array fragment should have predicted values");
		CHECK(View.GetFragmentData<FTestFragment_Array>().Value.Num() == 1);
		INFO("Potentially moved array fragment should have predicted values");
		CHECK(View.GetFragmentData<FTestFragment_Array>().Value[0] == EntityIndex);
	}
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Commands::BuildEntitiesWithFragments", "[Mass][Commands][Debug]")
{
	const int32 EntitiesPerChunk = EntityManager->DebugGetArchetypeEntitiesCountPerChunk(FloatsIntsArchetype);
	const int32 Count = static_cast<int32>(static_cast<float>(EntitiesPerChunk) * 2.5f);

	TArray<FMassEntityHandle> Entities;
	for (int32 Index = 0; Index < Count; ++Index)
	{
		Entities.Add(EntityManager->ReserveEntity());
		EntityManager->Defer().PushCommand<FMassCommandAddFragmentInstances>(Entities.Last(), FTestFragment_Int(Index), FTestFragment_Float(static_cast<float>(Index)));
	}

	INFO("All entities created should be in FloatsIntsArchetype before flush");
	CHECK(EntityManager->DebugGetArchetypeEntitiesCount(FloatsIntsArchetype) == 0);
	EntityManager->FlushCommands();
	INFO("All entities created should be in FloatsIntsArchetype after flush");
	CHECK(EntityManager->DebugGetArchetypeEntitiesCount(FloatsIntsArchetype) == Entities.Num());

	for (int32 Index = 0; Index < Entities.Num(); ++Index)
	{
		FMassEntityView View(FloatsIntsArchetype, Entities[Index]);
		INFO("Should have predicted values");
		CHECK(View.GetFragmentData<FTestFragment_Int>().Value == Index);
		INFO("Should have predicted values");
		CHECK(View.GetFragmentData<FTestFragment_Float>().Value == static_cast<float>(Index));
	}
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Commands::BuildEntitiesInHoles", "[Mass][Commands][Debug]")
{
	const int32 EntitiesPerChunk = EntityManager->DebugGetArchetypeEntitiesCountPerChunk(FloatsIntsArchetype);
	const int32 Count = static_cast<int32>(static_cast<float>(EntitiesPerChunk) * 1.25f) * 2; // making sure it's even

	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(FloatsIntsArchetype, Count, Entities);
	FMath::SRandInit(0);
	Algo::RandomShuffle(Entities);
	EntityManager->BatchDestroyEntities(MakeArrayView(Entities.GetData(), Entities.Num()/2));

	Entities.Reset();
	for (int32 Index = 0; Index < EntitiesPerChunk; ++Index)
	{
		Entities.Add(EntityManager->ReserveEntity());
		EntityManager->Defer().PushCommand<FMassCommandAddFragmentInstances>(Entities.Last(), FTestFragment_Int(Index), FTestFragment_Float(static_cast<float>(Index)));
	}

	INFO("All entities created should be in FloatsIntsArchetype before flush");
	CHECK(EntityManager->DebugGetArchetypeEntitiesCount(FloatsIntsArchetype) == Count / 2);
	EntityManager->FlushCommands();
	INFO("All entities created should be in FloatsIntsArchetype after flush");
	CHECK(EntityManager->DebugGetArchetypeEntitiesCount(FloatsIntsArchetype) == Count / 2 + Entities.Num());

	for (int32 Index = 0; Index < Entities.Num(); ++Index)
	{
		FMassEntityView View(FloatsIntsArchetype, Entities[Index]);
		INFO("Should have predicted values");
		CHECK(View.GetFragmentData<FTestFragment_Int>().Value == Index);
		INFO("Should have predicted values");
		CHECK(View.GetFragmentData<FTestFragment_Float>().Value == static_cast<float>(Index));
	}
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Commands::BuildEntitiesWithFragmentInstances", "[Mass][Commands][Debug]")
{
	const int32 EntitiesPerChunk = EntityManager->DebugGetArchetypeEntitiesCountPerChunk(FloatsIntsArchetype);
	const int32 Count = static_cast<int32>(static_cast<float>(EntitiesPerChunk) * 2.5f);

	TArray<FMassEntityHandle> Entities;
	for (int32 Index = 0; Index < Count; ++Index)
	{
		Entities.Add(EntityManager->ReserveEntity());
		EntityManager->Defer().PushCommand<FMassCommandBuildEntity>(Entities.Last(), FTestFragment_Int(Index), FTestFragment_Float(static_cast<float>(Index)));
	}

	INFO("All entities created should be in FloatsIntsArchetype before flush");
	CHECK(EntityManager->DebugGetArchetypeEntitiesCount(FloatsIntsArchetype) == 0);
	EntityManager->FlushCommands();
	INFO("All entities created should be in FloatsIntsArchetype after flush");
	CHECK(EntityManager->DebugGetArchetypeEntitiesCount(FloatsIntsArchetype) == Entities.Num());

	for (int32 Index = 0; Index < Entities.Num(); ++Index)
	{
		FMassEntityView View(FloatsIntsArchetype, Entities[Index]);
		INFO("Should have predicted values");
		CHECK(View.GetFragmentData<FTestFragment_Int>().Value == Index);
		INFO("Should have predicted values");
		CHECK(View.GetFragmentData<FTestFragment_Float>().Value == static_cast<float>(Index));
	}
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Commands::DeferredFunction", "[Mass][Commands][Debug]")
{
	constexpr int32 Count = 5;
	const int32 Offset = 1000;

	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(IntsArchetype, Count, Entities);

	int32 EntityIndex = 0;
	for (FMassEntityHandle Entity : Entities)
	{
		FMassEntityView View(IntsArchetype, Entity);
		View.GetFragmentData<FTestFragment_Int>().Value = Offset + EntityIndex++;

		EntityManager->Defer().PushCommand<FMassDeferredSetCommand>([Entity, Archetype = IntsArchetype, Offset](FMassEntityManager&)
			{
				FMassEntityView View(Archetype, Entity);
				View.GetFragmentData<FTestFragment_Int>().Value -= Offset;
			});
	}

	EntityManager->FlushCommands();

	for (EntityIndex = 0; EntityIndex < Entities.Num(); ++EntityIndex)
	{
		FMassEntityView View(IntsArchetype, Entities[EntityIndex]);
		INFO("Should have predicted values");
		CHECK(View.GetFragmentData<FTestFragment_Int>().Value == EntityIndex);
	}
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Commands::PushWhileFlushing", "[Mass][Commands][Debug]")
{
	constexpr int32 Count = 5;

	// here's what we want to do:
	// 1. Create a Count number of Int entities
	// 2. Register TagA observer that will add a float fragment when the tag is added
	//	a. The observer will use EntityManager.Defer() directly for the testing purposes - it should use Context.Defer() in real world scenarios
	// 3. Add TagA to all the created Entities
	// 4. Test if all the affected entities have the float fragment after the flushing

	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(IntsArchetype, Count, Entities);
	for (const FMassEntityHandle& EntityHandle : Entities)
	{
		INFO("None of the freshly created entities is expected to contain a float fragment");
		CHECK(EntityManager->GetFragmentDataPtr<FTestFragment_Float>(EntityHandle) == nullptr);
	}

	UMassLLTProcessorBase* ObserverProcessor = NewTestProcessor<UMassLLTProcessorBase>(EntityManager);
	ObserverProcessor->ForEachEntityChunkExecutionFunction = [](FMassExecutionContext& Context)
		{
			for (const FMassEntityHandle& EntityHandle : Context.GetEntities())
			{
				Context.GetEntityManagerChecked().Defer().AddFragment<FTestFragment_Float>(EntityHandle);
			}
		};
	FMassObserverManager& ObserverManager = EntityManager->GetObserverManager();
	ObserverManager.AddObserverInstance(FTestTag_A::StaticStruct(), EMassObservedOperationFlags::Add, ObserverProcessor);

	EntityManager->Defer().PushCommand<FMassCommandAddTag<FTestTag_A>>(Entities);
	for (const FMassEntityHandle& EntityHandle : Entities)
	{
		INFO("Pushing the AddTag command should not result in adding the float fragment");
		CHECK(EntityManager->GetFragmentDataPtr<FTestFragment_Float>(EntityHandle) == nullptr);
	}

	EntityManager->FlushCommands();

	for (const FMassEntityHandle& EntityHandle : Entities)
	{
		INFO("After flushing all the observed entities should have the float fragment");
		CHECK(EntityManager->GetFragmentDataPtr<FTestFragment_Float>(EntityHandle) != nullptr);
	}
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Commands::MoveHandleArrays", "[Mass][Commands][Debug]")
{
	const int32 EntitiesPerChunk = EntityManager->DebugGetArchetypeEntitiesCountPerChunk(FloatsIntsArchetype);
	const int32 Count = static_cast<int32>(static_cast<float>(EntitiesPerChunk) * 2.5f);

	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(IntsArchetype, Count, Entities);
	EntityManager->BatchCreateEntities(FloatsArchetype, Count, Entities);

	TArray<FMassArchetypeEntityCollection> EntityCollections;
	UE::Mass::Utils::CreateEntityCollections(*EntityManager.Get(), Entities, FMassArchetypeEntityCollection::NoDuplicates, EntityCollections);
	EntityManager->BatchChangeTagsForEntities(EntityCollections, FMassTagBitSet(FTestTag_A::StaticStruct()), FMassTagBitSet());

	// verify that original archetypes no longer host any entities
	INFO("Original archetypes are empty after adding a tag to all entities");
	CHECK(EntityManager->DebugGetArchetypeEntitiesCount(IntsArchetype) == 0);
	CHECK(EntityManager->DebugGetArchetypeEntitiesCount(FloatsArchetype) == 0);

	EntityManager->Defer().PushCommand<FMassCommandRemoveTag<FTestTag_A>>(MoveTemp(Entities));
	EntityManager->FlushCommands();

	INFO("All the entities moved back to the original archetypes");
	CHECK(EntityManager->DebugGetArchetypeEntitiesCount(IntsArchetype) == Count);
	CHECK(EntityManager->DebugGetArchetypeEntitiesCount(FloatsArchetype) == Count);
}

//----------------------------------------------------------------------//
// FMassCommandAddElement / FMassCommandRemoveElement tests
//----------------------------------------------------------------------//
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Commands::AddElement::OnlyTags", "[Mass][Commands][Debug]")
{
	const int32 Count = 5;
	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(IntsArchetype, Count, Entities);

	for (const FMassEntityHandle& Entity : Entities)
	{
		INFO("Entity should not have TagA before the command");
		CHECK_FALSE(EntityManager->DoesEntityHaveElement(Entity, FTestTag_A::StaticStruct()));
	}

	FMassCommandAddElement& Command = EntityManager->Defer().PushUniqueCommand<FMassCommandAddElement>(FTestTag_A::StaticStruct());
	for (const FMassEntityHandle& Entity : Entities)
	{
		Command.Add(Entity);
	}

	EntityManager->FlushCommands();

	for (const FMassEntityHandle& Entity : Entities)
	{
		INFO("Entity should have TagA after flushing");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestTag_A::StaticStruct()));
		INFO("Entity should still have FTestFragment_Int");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestFragment_Int::StaticStruct()));
	}
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Commands::AddElement::OnlyFragments", "[Mass][Commands][Debug]")
{
	const int32 Count = 5;
	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(IntsArchetype, Count, Entities);

	for (const FMassEntityHandle& Entity : Entities)
	{
		INFO("Entity should not have FTestFragment_Float before the command");
		CHECK_FALSE(EntityManager->DoesEntityHaveElement(Entity, FTestFragment_Float::StaticStruct()));
	}

	FMassCommandAddElement& Command = EntityManager->Defer().PushUniqueCommand<FMassCommandAddElement>(FTestFragment_Float::StaticStruct());
	for (const FMassEntityHandle& Entity : Entities)
	{
		Command.Add(Entity);
	}

	EntityManager->FlushCommands();

	for (const FMassEntityHandle& Entity : Entities)
	{
		INFO("Entity should have FTestFragment_Float after flushing");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestFragment_Float::StaticStruct()));
		INFO("Entity should still have FTestFragment_Int");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestFragment_Int::StaticStruct()));
	}
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Commands::RemoveElement::OnlyTags", "[Mass][Commands][Debug]")
{
	const int32 Count = 5;
	const FMassArchetypeHandle IntsTagAArchetype = EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct(), FTestTag_A::StaticStruct() });

	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(IntsTagAArchetype, Count, Entities);

	for (const FMassEntityHandle& Entity : Entities)
	{
		INFO("Entity should have TagA before removal");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestTag_A::StaticStruct()));
	}

	FMassCommandRemoveElement& Command = EntityManager->Defer().PushUniqueCommand<FMassCommandRemoveElement>(FTestTag_A::StaticStruct());
	for (const FMassEntityHandle& Entity : Entities)
	{
		Command.Add(Entity);
	}

	EntityManager->FlushCommands();

	for (const FMassEntityHandle& Entity : Entities)
	{
		INFO("Entity should no longer have TagA after flushing");
		CHECK_FALSE(EntityManager->DoesEntityHaveElement(Entity, FTestTag_A::StaticStruct()));
		INFO("Entity should still have FTestFragment_Int");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestFragment_Int::StaticStruct()));
	}
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Commands::RemoveElement::OnlyFragments", "[Mass][Commands][Debug]")
{
	const int32 Count = 5;
	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(FloatsIntsArchetype, Count, Entities);

	for (const FMassEntityHandle& Entity : Entities)
	{
		INFO("Entity should have FTestFragment_Float before removal");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestFragment_Float::StaticStruct()));
	}

	FMassCommandRemoveElement& Command = EntityManager->Defer().PushUniqueCommand<FMassCommandRemoveElement>(FTestFragment_Float::StaticStruct());
	for (const FMassEntityHandle& Entity : Entities)
	{
		Command.Add(Entity);
	}

	EntityManager->FlushCommands();

	for (const FMassEntityHandle& Entity : Entities)
	{
		INFO("Entity should no longer have FTestFragment_Float");
		CHECK_FALSE(EntityManager->DoesEntityHaveElement(Entity, FTestFragment_Float::StaticStruct()));
		INFO("Entity should still have FTestFragment_Int");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestFragment_Int::StaticStruct()));
		INFO("Entity should have moved to IntsArchetype");
		CHECK(EntityManager->GetArchetypeForEntity(Entity) == IntsArchetype);
	}
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Commands::RemoveElement::OnlyConstSharedFragments", "[Mass][Commands][Debug]")
{
	const int32 Count = 5;
	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(IntsArchetype, Count, Entities);

	// Add a const shared fragment to all entities
	FTestConstSharedFragment_Int SharedFragmentInstance(42);
	FConstSharedStruct ConstSharedStruct = EntityManager->GetOrCreateConstSharedFragment(SharedFragmentInstance);
	for (const FMassEntityHandle& Entity : Entities)
	{
		EntityManager->AddConstSharedFragmentToEntity(Entity, ConstSharedStruct);
	}

	for (const FMassEntityHandle& Entity : Entities)
	{
		INFO("Entity should have const shared fragment before removal");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestConstSharedFragment_Int::StaticStruct()));
	}

	FMassCommandRemoveElement& Command = EntityManager->Defer().PushUniqueCommand<FMassCommandRemoveElement>(FTestConstSharedFragment_Int::StaticStruct());
	for (const FMassEntityHandle& Entity : Entities)
	{
		Command.Add(Entity);
	}

	EntityManager->FlushCommands();

	for (const FMassEntityHandle& Entity : Entities)
	{
		INFO("Entity should no longer have const shared fragment");
		CHECK_FALSE(EntityManager->DoesEntityHaveElement(Entity, FTestConstSharedFragment_Int::StaticStruct()));
		INFO("Entity should still have FTestFragment_Int");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestFragment_Int::StaticStruct()));
	}
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Commands::RemoveElement::MixedTypes", "[Mass][Commands][Debug]")
{
	constexpr int32 Count = 5;
	const FMassArchetypeHandle FloatsIntsTagAArchetype = EntityManager->CreateArchetype(
		{ FTestFragment_Int::StaticStruct(), FTestFragment_Float::StaticStruct(), FTestTag_A::StaticStruct() });

	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(FloatsIntsTagAArchetype, Count, Entities);

	// Add a const shared fragment to all entities
	FTestConstSharedFragment_Int ConstSharedInstance(42);
	FConstSharedStruct ConstSharedStruct = EntityManager->GetOrCreateConstSharedFragment(ConstSharedInstance);
	for (const FMassEntityHandle& Entity : Entities)
	{
		EntityManager->AddConstSharedFragmentToEntity(Entity, ConstSharedStruct);
	}

	// Add a mutable shared fragment to all entities
	FTestSharedFragment_Int SharedInstance(99);
	FSharedStruct SharedStruct = FSharedStruct::Make(SharedInstance);
	FMassArchetypeSharedFragmentValues SharedFragmentValues;
	SharedFragmentValues.Add(SharedStruct);

	TArray<FMassArchetypeEntityCollection> EntityCollections;
	UE::Mass::Utils::CreateEntityCollections(*EntityManager.Get(), Entities, FMassArchetypeEntityCollection::NoDuplicates, EntityCollections);
	EntityManager->BatchAddSharedFragmentsForEntities(EntityCollections, SharedFragmentValues);

	for (const FMassEntityHandle& Entity : Entities)
	{
		INFO("Entity should have all elements before removal");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestFragment_Float::StaticStruct()));
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestTag_A::StaticStruct()));
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestConstSharedFragment_Int::StaticStruct()));
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestSharedFragment_Int::StaticStruct()));
	}

	// Push four separate RemoveElement commands for all element types
	FMassCommandRemoveElement& RemoveFragmentCmd = EntityManager->Defer().PushUniqueCommand<FMassCommandRemoveElement>(FTestFragment_Float::StaticStruct());
	FMassCommandRemoveElement& RemoveTagCmd = EntityManager->Defer().PushUniqueCommand<FMassCommandRemoveElement>(FTestTag_A::StaticStruct());
	FMassCommandRemoveElement& RemoveConstSharedCmd = EntityManager->Defer().PushUniqueCommand<FMassCommandRemoveElement>(FTestConstSharedFragment_Int::StaticStruct());
	FMassCommandRemoveElement& RemoveSharedCmd = EntityManager->Defer().PushUniqueCommand<FMassCommandRemoveElement>(FTestSharedFragment_Int::StaticStruct());
	for (const FMassEntityHandle& Entity : Entities)
	{
		RemoveFragmentCmd.Add(Entity);
		RemoveTagCmd.Add(Entity);
		RemoveConstSharedCmd.Add(Entity);
		RemoveSharedCmd.Add(Entity);
	}

	EntityManager->FlushCommands();

	for (const FMassEntityHandle& Entity : Entities)
	{
		INFO("Entity should still have FTestFragment_Int");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestFragment_Int::StaticStruct()));
		INFO("Entity should no longer have FTestFragment_Float");
		CHECK_FALSE(EntityManager->DoesEntityHaveElement(Entity, FTestFragment_Float::StaticStruct()));
		INFO("Entity should no longer have TagA");
		CHECK_FALSE(EntityManager->DoesEntityHaveElement(Entity, FTestTag_A::StaticStruct()));
		INFO("Entity should no longer have const shared");
		CHECK_FALSE(EntityManager->DoesEntityHaveElement(Entity, FTestConstSharedFragment_Int::StaticStruct()));
		INFO("Entity should no longer have shared");
		CHECK_FALSE(EntityManager->DoesEntityHaveElement(Entity, FTestSharedFragment_Int::StaticStruct()));
	}
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Commands::AddRemoveElement::MixedTypes", "[Mass][Commands][Debug]")
{
	constexpr int32 Count = 5;
	const FMassArchetypeHandle IntsTagAArchetype = EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct(), FTestTag_A::StaticStruct() });

	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(IntsTagAArchetype, Count, Entities);

	// Add a const shared fragment to all entities
	FTestConstSharedFragment_Int SharedFragmentInstance(42);
	FConstSharedStruct ConstSharedStruct = EntityManager->GetOrCreateConstSharedFragment(SharedFragmentInstance);
	for (const FMassEntityHandle& Entity : Entities)
	{
		EntityManager->AddConstSharedFragmentToEntity(Entity, ConstSharedStruct);
	}

	// Add a fragment and a tag via AddElement
	FMassCommandAddElement& AddFragmentCmd = EntityManager->Defer().PushUniqueCommand<FMassCommandAddElement>(FTestFragment_Float::StaticStruct());
	FMassCommandAddElement& AddTagCmd = EntityManager->Defer().PushUniqueCommand<FMassCommandAddElement>(FTestTag_B::StaticStruct());
	// Remove a tag and a const shared fragment via RemoveElement
	FMassCommandRemoveElement& RemoveTagCmd = EntityManager->Defer().PushUniqueCommand<FMassCommandRemoveElement>(FTestTag_A::StaticStruct());
	FMassCommandRemoveElement& RemoveSharedCmd = EntityManager->Defer().PushUniqueCommand<FMassCommandRemoveElement>(FTestConstSharedFragment_Int::StaticStruct());

	for (const FMassEntityHandle& Entity : Entities)
	{
		AddFragmentCmd.Add(Entity);
		AddTagCmd.Add(Entity);
		RemoveTagCmd.Add(Entity);
		RemoveSharedCmd.Add(Entity);
	}

	EntityManager->FlushCommands();

	for (const FMassEntityHandle& Entity : Entities)
	{
		INFO("Entity should have FTestFragment_Int");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestFragment_Int::StaticStruct()));
		INFO("Entity should have FTestFragment_Float");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestFragment_Float::StaticStruct()));
		INFO("Entity should have TagB");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestTag_B::StaticStruct()));
		INFO("Entity should no longer have TagA");
		CHECK_FALSE(EntityManager->DoesEntityHaveElement(Entity, FTestTag_A::StaticStruct()));
		INFO("Entity should no longer have const shared fragment");
		CHECK_FALSE(EntityManager->DoesEntityHaveElement(Entity, FTestConstSharedFragment_Int::StaticStruct()));
	}
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Commands::RemoveElement::OnlySharedFragments", "[Mass][Commands][Debug]")
{
	constexpr int32 Count = 5;
	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(IntsArchetype, Count, Entities);

	// Add a mutable shared fragment to all entities
	FTestSharedFragment_Int SharedFragmentInstance(42);
	FSharedStruct SharedStruct = FSharedStruct::Make(SharedFragmentInstance);
	FMassArchetypeSharedFragmentValues SharedFragmentValues;
	SharedFragmentValues.Add(SharedStruct);

	TArray<FMassArchetypeEntityCollection> EntityCollections;
	UE::Mass::Utils::CreateEntityCollections(*EntityManager.Get(), Entities, FMassArchetypeEntityCollection::NoDuplicates, EntityCollections);
	EntityManager->BatchAddSharedFragmentsForEntities(EntityCollections, SharedFragmentValues);

	for (const FMassEntityHandle& Entity : Entities)
	{
		INFO("Entity should have shared fragment before removal");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestSharedFragment_Int::StaticStruct()));
	}

	FMassCommandRemoveElement& Command = EntityManager->Defer().PushUniqueCommand<FMassCommandRemoveElement>(FTestSharedFragment_Int::StaticStruct());
	for (const FMassEntityHandle& Entity : Entities)
	{
		Command.Add(Entity);
	}

	EntityManager->FlushCommands();

	for (const FMassEntityHandle& Entity : Entities)
	{
		INFO("Entity should no longer have shared fragment");
		CHECK_FALSE(EntityManager->DoesEntityHaveElement(Entity, FTestSharedFragment_Int::StaticStruct()));
		INFO("Entity should still have FTestFragment_Int");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestFragment_Int::StaticStruct()));
	}
}

// DISABLED in LLT: the rejection path is a `testableCheckfReturn` guard (see ConversionGuide section 7) that
// runs a real checkf with no recovery branch when TestsInProgress==0, crashing the flush. FEnsureScope cannot
// absorb a check. This negative path stays covered by the automation suite.
DISABLED_TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Commands::AddElement::RejectsSharedFragment", "[Mass][Commands][Debug]")
{
	constexpr int32 Count = 1;
	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(IntsArchetype, Count, Entities);

	FMassCommandAddElement& Command = EntityManager->Defer().PushUniqueCommand<FMassCommandAddElement>(FTestSharedFragment_Int::StaticStruct());
	Command.Add(Entities[0]);

	REQUIRE_ENSURE_MSG("Only tags, fragments, and sparse elements can be added via this API", EntityManager->FlushCommands());
}

// DISABLED in LLT: testableCheckfReturn guard crashes the flush outside the automation framework (see RejectsSharedFragment).
DISABLED_TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Commands::AddElement::RejectsConstSharedFragment", "[Mass][Commands][Debug]")
{
	constexpr int32 Count = 1;
	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(IntsArchetype, Count, Entities);

	FMassCommandAddElement& Command = EntityManager->Defer().PushUniqueCommand<FMassCommandAddElement>(FTestConstSharedFragment_Int::StaticStruct());
	Command.Add(Entities[0]);

	REQUIRE_ENSURE_MSG("Only tags, fragments, and sparse elements can be added via this API", EntityManager->FlushCommands());
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Commands::BatchChangeComposition::RemovesSharedFragments", "[Mass][Commands][Debug]")
{
	constexpr int32 Count = 5;
	const FMassArchetypeHandle IntsTagAArchetype = EntityManager->CreateArchetype(
		{ FTestFragment_Int::StaticStruct(), FTestTag_A::StaticStruct() });

	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(IntsTagAArchetype, Count, Entities);

	// Add a const shared fragment to all entities
	FTestConstSharedFragment_Int ConstSharedInstance(42);
	FConstSharedStruct ConstSharedStruct = EntityManager->GetOrCreateConstSharedFragment(ConstSharedInstance);
	for (const FMassEntityHandle& Entity : Entities)
	{
		EntityManager->AddConstSharedFragmentToEntity(Entity, ConstSharedStruct);
	}

	for (const FMassEntityHandle& Entity : Entities)
	{
		INFO("Entity should have const shared before removal");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestConstSharedFragment_Int::StaticStruct()));
		INFO("Entity should have TagA before removal");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestTag_A::StaticStruct()));
	}

	// Remove tag + const shared via BatchChangeCompositionForEntities directly
	FMassElementBitSet ElementsToRemove;
	ElementsToRemove.Add(FTestTag_A::StaticStruct());
	ElementsToRemove.Add(FTestConstSharedFragment_Int::StaticStruct());

	TArray<FMassArchetypeEntityCollection> EntityCollections;
	UE::Mass::Utils::CreateEntityCollections(*EntityManager.Get(), Entities, FMassArchetypeEntityCollection::NoDuplicates, EntityCollections);
	EntityManager->BatchChangeCompositionForEntities(EntityCollections, FMassElementBitSet(), ElementsToRemove);

	for (const FMassEntityHandle& Entity : Entities)
	{
		INFO("Entity should still have FTestFragment_Int");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestFragment_Int::StaticStruct()));
		INFO("Entity should no longer have TagA");
		CHECK_FALSE(EntityManager->DoesEntityHaveElement(Entity, FTestTag_A::StaticStruct()));
		INFO("Entity should no longer have const shared");
		CHECK_FALSE(EntityManager->DoesEntityHaveElement(Entity, FTestConstSharedFragment_Int::StaticStruct()));
	}
}

//----------------------------------------------------------------------//
// FMassCommandRemoveElements tests
//----------------------------------------------------------------------//
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Commands::RemoveElements::TemplatedMixedTypes", "[Mass][Commands][Debug]")
{
	constexpr int32 Count = 5;
	const FMassArchetypeHandle IntsFloatsTagAArchetype = EntityManager->CreateArchetype(
		{ FTestFragment_Int::StaticStruct(), FTestFragment_Float::StaticStruct(), FTestTag_A::StaticStruct() });

	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(IntsFloatsTagAArchetype, Count, Entities);

	// Add a const shared fragment
	FTestConstSharedFragment_Int ConstSharedInstance(42);
	FConstSharedStruct ConstSharedStruct = EntityManager->GetOrCreateConstSharedFragment(ConstSharedInstance);
	for (const FMassEntityHandle& Entity : Entities)
	{
		EntityManager->AddConstSharedFragmentToEntity(Entity, ConstSharedStruct);
	}

	// Add a sparse fragment
	TArray<FMassArchetypeEntityCollection> EntityCollections;
	UE::Mass::Utils::CreateEntityCollections(*EntityManager.Get(), Entities, FMassArchetypeEntityCollection::NoDuplicates, EntityCollections);
	EntityManager->BatchAddSparseElementToEntities(EntityCollections, FTestFragment_SparseInt::StaticStruct());

	for (const FMassEntityHandle& Entity : Entities)
	{
		INFO("Entity should have sparse before removal");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestFragment_SparseInt::StaticStruct()));
	}

	// Remove fragment + tag + const shared + sparse in one command
	EntityManager->Defer().PushCommand<FMassCommandRemoveElements<FTestFragment_Float, FTestTag_A, FTestConstSharedFragment_Int, FTestFragment_SparseInt>>(Entities);

	EntityManager->FlushCommands();

	for (const FMassEntityHandle& Entity : Entities)
	{
		INFO("Entity should still have FTestFragment_Int");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestFragment_Int::StaticStruct()));
		INFO("Entity should no longer have FTestFragment_Float");
		CHECK_FALSE(EntityManager->DoesEntityHaveElement(Entity, FTestFragment_Float::StaticStruct()));
		INFO("Entity should no longer have TagA");
		CHECK_FALSE(EntityManager->DoesEntityHaveElement(Entity, FTestTag_A::StaticStruct()));
		INFO("Entity should no longer have const shared");
		CHECK_FALSE(EntityManager->DoesEntityHaveElement(Entity, FTestConstSharedFragment_Int::StaticStruct()));
		INFO("Entity should no longer have sparse");
		CHECK_FALSE(EntityManager->DoesEntityHaveElement(Entity, FTestFragment_SparseInt::StaticStruct()));
	}
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Commands::RemoveElements::RuntimeMixedTypes", "[Mass][Commands][Debug]")
{
	constexpr int32 Count = 5;
	const FMassArchetypeHandle IntsFloatsTagAArchetype = EntityManager->CreateArchetype(
		{ FTestFragment_Int::StaticStruct(), FTestFragment_Float::StaticStruct(), FTestTag_A::StaticStruct() });

	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(IntsFloatsTagAArchetype, Count, Entities);

	// Add a const shared fragment
	FTestConstSharedFragment_Int ConstSharedInstance(42);
	FConstSharedStruct ConstSharedStruct = EntityManager->GetOrCreateConstSharedFragment(ConstSharedInstance);
	for (const FMassEntityHandle& Entity : Entities)
	{
		EntityManager->AddConstSharedFragmentToEntity(Entity, ConstSharedStruct);
	}

	// Add a sparse fragment
	TArray<FMassArchetypeEntityCollection> EntityCollections;
	UE::Mass::Utils::CreateEntityCollections(*EntityManager.Get(), Entities, FMassArchetypeEntityCollection::NoDuplicates, EntityCollections);
	EntityManager->BatchAddSparseElementToEntities(EntityCollections, FTestFragment_SparseInt::StaticStruct());

	// Remove fragment + tag + const shared + sparse via runtime command
	const UScriptStruct* ElementTypes[] = {
		FTestFragment_Float::StaticStruct(), FTestTag_A::StaticStruct(),
		FTestConstSharedFragment_Int::StaticStruct(), FTestFragment_SparseInt::StaticStruct()
	};
	FMassCommandRemoveElementList& Cmd = EntityManager->Defer().PushUniqueCommand<FMassCommandRemoveElementList>(ElementTypes);
	Cmd.Add(Entities);

	EntityManager->FlushCommands();

	for (const FMassEntityHandle& Entity : Entities)
	{
		INFO("Entity should still have FTestFragment_Int");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestFragment_Int::StaticStruct()));
		INFO("Entity should no longer have FTestFragment_Float");
		CHECK_FALSE(EntityManager->DoesEntityHaveElement(Entity, FTestFragment_Float::StaticStruct()));
		INFO("Entity should no longer have TagA");
		CHECK_FALSE(EntityManager->DoesEntityHaveElement(Entity, FTestTag_A::StaticStruct()));
		INFO("Entity should no longer have const shared");
		CHECK_FALSE(EntityManager->DoesEntityHaveElement(Entity, FTestConstSharedFragment_Int::StaticStruct()));
		INFO("Entity should no longer have sparse");
		CHECK_FALSE(EntityManager->DoesEntityHaveElement(Entity, FTestFragment_SparseInt::StaticStruct()));
	}
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Commands::RemoveElements::ConvenienceMethod", "[Mass][Commands][Debug]")
{
	constexpr int32 Count = 5;
	const FMassArchetypeHandle IntsFloatsTagAArchetype = EntityManager->CreateArchetype(
		{ FTestFragment_Int::StaticStruct(), FTestFragment_Float::StaticStruct(), FTestTag_A::StaticStruct() });

	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(IntsFloatsTagAArchetype, Count, Entities);

	// Add a const shared fragment
	FTestConstSharedFragment_Int ConstSharedInstance(42);
	FConstSharedStruct ConstSharedStruct = EntityManager->GetOrCreateConstSharedFragment(ConstSharedInstance);
	for (const FMassEntityHandle& Entity : Entities)
	{
		EntityManager->AddConstSharedFragmentToEntity(Entity, ConstSharedStruct);
	}

	// Add a sparse fragment
	TArray<FMassArchetypeEntityCollection> EntityCollections;
	UE::Mass::Utils::CreateEntityCollections(*EntityManager.Get(), Entities, FMassArchetypeEntityCollection::NoDuplicates, EntityCollections);
	EntityManager->BatchAddSparseElementToEntities(EntityCollections, FTestFragment_SparseInt::StaticStruct());

	// Use convenience method with all element categories
	EntityManager->Defer().RemoveElements<FTestFragment_Float, FTestTag_A, FTestConstSharedFragment_Int, FTestFragment_SparseInt>(Entities);

	EntityManager->FlushCommands();

	for (const FMassEntityHandle& Entity : Entities)
	{
		INFO("Entity should still have FTestFragment_Int");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestFragment_Int::StaticStruct()));
		INFO("Entity should no longer have FTestFragment_Float");
		CHECK_FALSE(EntityManager->DoesEntityHaveElement(Entity, FTestFragment_Float::StaticStruct()));
		INFO("Entity should no longer have TagA");
		CHECK_FALSE(EntityManager->DoesEntityHaveElement(Entity, FTestTag_A::StaticStruct()));
		INFO("Entity should no longer have const shared");
		CHECK_FALSE(EntityManager->DoesEntityHaveElement(Entity, FTestConstSharedFragment_Int::StaticStruct()));
		INFO("Entity should no longer have sparse");
		CHECK_FALSE(EntityManager->DoesEntityHaveElement(Entity, FTestFragment_SparseInt::StaticStruct()));
	}
}

//----------------------------------------------------------------------//
// Add command gap tests
//----------------------------------------------------------------------//
// DISABLED in LLT: testableCheckfReturn guard crashes the flush outside the automation framework (see RejectsSharedFragment).
DISABLED_TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Commands::AddElement::RejectsChunkFragment", "[Mass][Commands][Debug]")
{
	constexpr int32 Count = 1;
	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(IntsArchetype, Count, Entities);

	FMassCommandAddElement& Cmd = EntityManager->Defer().PushUniqueCommand<FMassCommandAddElement>(FTestChunkFragment_Int::StaticStruct());
	Cmd.Add(Entities[0]);

	REQUIRE_ENSURE_MSG("chunk fragments require dedicated APIs", EntityManager->FlushCommands());
}

// DISABLED in LLT: testableCheckfReturn guard crashes outside the automation framework (see RejectsSharedFragment).
DISABLED_TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Commands::BatchChangeComposition::RejectsSharedAdd", "[Mass][Commands][Debug]")
{
	constexpr int32 Count = 1;
	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(IntsArchetype, Count, Entities);

	TArray<FMassArchetypeEntityCollection> EntityCollections;
	UE::Mass::Utils::CreateEntityCollections(*EntityManager.Get(), Entities, FMassArchetypeEntityCollection::NoDuplicates, EntityCollections);

	FMassElementBitSet SharedBits;
	SharedBits.Add(FTestConstSharedFragment_Int::StaticStruct());

	REQUIRE_ENSURE_MSG("ElementsToAdd contains shared, chunk, or sparse element types",
		EntityManager->BatchChangeCompositionForEntities(EntityCollections, SharedBits, FMassElementBitSet()));
}

// DISABLED in LLT: testableCheckfReturn guard crashes outside the automation framework (see RejectsSharedFragment).
DISABLED_TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Commands::BatchChangeComposition::RejectsSparseAdd", "[Mass][Commands][Debug]")
{
	constexpr int32 Count = 1;
	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(IntsArchetype, Count, Entities);

	TArray<FMassArchetypeEntityCollection> EntityCollections;
	UE::Mass::Utils::CreateEntityCollections(*EntityManager.Get(), Entities, FMassArchetypeEntityCollection::NoDuplicates, EntityCollections);

	FMassElementBitSet SparseBits;
	SparseBits.Add(FTestFragment_SparseInt::StaticStruct());

	REQUIRE_ENSURE_MSG("ElementsToAdd contains shared, chunk, or sparse element types",
		EntityManager->BatchChangeCompositionForEntities(EntityCollections, SparseBits, FMassElementBitSet()));
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Commands::AddElementsWithSharedFragments::AllTypes", "[Mass][Commands][Debug]")
{
	constexpr int32 Count = 5;
	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(IntsArchetype, Count, Entities);

	// Prepare const shared fragment value
	const FTestConstSharedFragment_Int ConstSharedInstance(42);
	const FConstSharedStruct ConstSharedStruct = EntityManager->GetOrCreateConstSharedFragment(ConstSharedInstance);

	// Add fragment + tag + sparse + const shared value in one command
	for (const FMassEntityHandle& Entity : Entities)
	{
		FMassArchetypeSharedFragmentValues SharedValues;
		SharedValues.Add(ConstSharedStruct);
		EntityManager->Defer().PushCommand<FMassCommandAddElementsWithSharedFragments<FTestFragment_Float, FTestTag_A, FTestFragment_SparseInt>>(
			Entity, MoveTemp(SharedValues));
	}

	EntityManager->FlushCommands();

	for (const FMassEntityHandle& Entity : Entities)
	{
		INFO("Entity should have FTestFragment_Int");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestFragment_Int::StaticStruct()));
		INFO("Entity should have FTestFragment_Float");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestFragment_Float::StaticStruct()));
		INFO("Entity should have TagA");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestTag_A::StaticStruct()));
		INFO("Entity should have const shared");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestConstSharedFragment_Int::StaticStruct()));
		INFO("Entity should have sparse");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestFragment_SparseInt::StaticStruct()));
	}
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Commands::AddElementsWithSharedFragments::DistinctValueGroups", "[Mass][Commands][Debug]")
{
	constexpr int32 CountPerGroup = 3;
	constexpr int32 GroupCount = 4;

	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(IntsArchetype, CountPerGroup * GroupCount, Entities);

	// one shared value per group, interleaved across entities so no group is contiguous in command order
	TArray<FConstSharedStruct> GroupValues;
	for (int32 GroupIndex = 0; GroupIndex < GroupCount; ++GroupIndex)
	{
		GroupValues.Add(EntityManager->GetOrCreateConstSharedFragment(FTestConstSharedFragment_Int(GroupIndex)));
	}

	for (int32 EntityIndex = 0; EntityIndex < Entities.Num(); ++EntityIndex)
	{
		FMassArchetypeSharedFragmentValues SharedValues;
		SharedValues.Add(GroupValues[EntityIndex % GroupCount]);
		EntityManager->Defer().PushCommand<FMassCommandAddElementsWithSharedFragments<FTestFragment_Float>>(
			Entities[EntityIndex], MoveTemp(SharedValues));
	}

	EntityManager->FlushCommands();

	for (int32 EntityIndex = 0; EntityIndex < Entities.Num(); ++EntityIndex)
	{
		const FTestConstSharedFragment_Int* SharedFragment
			= EntityManager->GetConstSharedFragmentDataPtr<FTestConstSharedFragment_Int>(Entities[EntityIndex]);
		INFO("Entity received a const shared fragment");
		REQUIRE(SharedFragment != nullptr);
		INFO("Entity received the value its own command carried");
		CHECK(SharedFragment->Value == EntityIndex % GroupCount);
	}
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Commands::SharedFragmentValuesMap::Identity", "[Mass][Commands][Debug]")
{
	const FSharedStruct SharedFloat = FSharedStruct::Make<FTestSharedFragment_Float>(1.f);

	auto MakeSet = [&SharedFloat](const FSharedStruct& SecondValue)
		{
			FMassArchetypeSharedFragmentValues Values;
			Values.Add(SharedFloat);
			Values.Add(SecondValue);
			Values.Sort();
			return Values;
		};

	const FSharedStruct SharedOne = FSharedStruct::Make<FTestSharedFragment_Int>(1);
	FMassArchetypeSharedFragmentValues First = MakeSet(SharedOne);
	FMassArchetypeSharedFragmentValues Second = MakeSet(FSharedStruct::Make<FTestSharedFragment_Int>(1));
	FMassArchetypeSharedFragmentValues FirstRepeated = MakeSet(SharedOne);

	INFO("The two sets hold equal values");
	CHECK(First.HasSameValues(Second));
	INFO("The two sets hold distinct instances");
	CHECK_FALSE(First.HasSameInstances(Second));

	UE::Mass::TSharedFragmentValuesMap<int32> Map;
	Map.FindOrAdd(MoveTemp(First)) = 1;
	Map.FindOrAdd(MoveTemp(Second)) = 2;

	INFO("Equal-valued but distinct instances get their own entries");
	CHECK(Map.Num() == 2);
	INFO("An equal-instance value set reuses its entry");
	CHECK(Map.FindOrAdd(MoveTemp(FirstRepeated)) == 1);
	INFO("An equal-instance value set adds no entry");
	CHECK(Map.Num() == 2);
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Commands::SharedFragmentValuesMap::UnsortedInput", "[Mass][Commands][Debug]")
{
	// unsorted value sets hash canonically, so an equal-instance key finds the right bucket
	// HasSameInstances rejects unsorted input outright, so such a key never matches an existing entry
	// that is the degeneration TSharedFragmentInstancesKeyFuncs documents for unsorted input
	// both guards are testableEnsureMsgf with a recovering failure arm, so the scope only absorbs the ensures
	FEnsureScope EnsureScope;

	const FSharedStruct SharedFloat = FSharedStruct::Make<FTestSharedFragment_Float>(1.f);

	auto MakeUnsortedSet = [&SharedFloat](const FSharedStruct& SecondValue)
		{
			FMassArchetypeSharedFragmentValues Values;
			Values.Add(SharedFloat);
			Values.Add(SecondValue);
			return Values;
		};

	const FSharedStruct SharedOne = FSharedStruct::Make<FTestSharedFragment_Int>(1);
	FMassArchetypeSharedFragmentValues First = MakeUnsortedSet(SharedOne);
	FMassArchetypeSharedFragmentValues Second = MakeUnsortedSet(FSharedStruct::Make<FTestSharedFragment_Int>(2));
	FMassArchetypeSharedFragmentValues FirstRepeated = MakeUnsortedSet(SharedOne);
	// opposite insertion order, so at least one of First and FirstReversed is out of canonical order
	FMassArchetypeSharedFragmentValues FirstReversed;
	FirstReversed.Add(SharedOne);
	FirstReversed.Add(SharedFloat);
	// copied before any GetTypeHash call so that no cached hash gets carried over
	FMassArchetypeSharedFragmentValues FirstSorted = FirstReversed;
	FirstSorted.Sort();

	INFO("Unsorted value sets differing only by insertion order hash alike");
	CHECK(GetTypeHash(First) == GetTypeHash(FirstReversed));
	INFO("An unsorted value set hashes as its sorted counterpart");
	CHECK(GetTypeHash(First) == GetTypeHash(FirstSorted));
	INFO("Equal-instance unsorted value sets share a bucket");
	CHECK(GetTypeHash(First) == GetTypeHash(FirstRepeated));

	UE::Mass::TSharedFragmentValuesMap<int32> Map;
	Map.FindOrAdd(MoveTemp(First)) = 1;
	Map.FindOrAdd(MoveTemp(Second)) = 2;

	INFO("Distinct value sets get their own entries");
	CHECK(Map.Num() == 2);
	INFO("An unsorted value set never matches an existing entry");
	CHECK(Map.FindOrAdd(MoveTemp(FirstRepeated)) != 1);
	INFO("Every unsorted set got its own entry");
	CHECK(Map.Num() == 3);
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Commands::AddFragmentInstancesWithSharedFragments::DistinctValueGroups", "[Mass][Commands][Debug]")
{
	constexpr int32 CountPerGroup = 3;
	constexpr int32 GroupCount = 4;

	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(IntsArchetype, CountPerGroup * GroupCount, Entities);

	TArray<FConstSharedStruct> GroupValues;
	for (int32 GroupIndex = 0; GroupIndex < GroupCount; ++GroupIndex)
	{
		GroupValues.Add(EntityManager->GetOrCreateConstSharedFragment(FTestConstSharedFragment_Int(GroupIndex)));
	}

	// interleaved so no group is contiguous in command order, and each entity's fragment value identifies its own command
	for (int32 EntityIndex = 0; EntityIndex < Entities.Num(); ++EntityIndex)
	{
		FMassArchetypeSharedFragmentValues SharedValues;
		SharedValues.Add(GroupValues[EntityIndex % GroupCount]);
		EntityManager->Defer().PushCommand<FMassCommandAddFragmentInstancesWithSharedFragments<FMassArchetypeSharedFragmentValues, FTestFragment_Float>>(
			Entities[EntityIndex], MoveTemp(SharedValues), FTestFragment_Float(float(EntityIndex)));
	}

	EntityManager->FlushCommands();

	for (int32 EntityIndex = 0; EntityIndex < Entities.Num(); ++EntityIndex)
	{
		const FMassEntityView EntityView(*EntityManager, Entities[EntityIndex]);
		INFO("Entity received the shared value its own command carried");
		CHECK(EntityView.GetConstSharedFragmentData<FTestConstSharedFragment_Int>().Value == EntityIndex % GroupCount);
		INFO("Entity received the fragment value its own command carried");
		CHECK(EntityView.GetFragmentData<FTestFragment_Float>().Value == float(EntityIndex));
	}
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Commands::AddElementList::AllTypes", "[Mass][Commands][Debug]")
{
	constexpr int32 Count = 5;
	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(IntsArchetype, Count, Entities);

	// Add fragment + tag + sparse in one runtime command
	const TArray<const UScriptStruct*> ElementTypes = { FTestFragment_Float::StaticStruct(), FTestTag_A::StaticStruct(), FTestFragment_SparseInt::StaticStruct() };
	FMassCommandAddElementList& Command = EntityManager->Defer().PushUniqueCommand<FMassCommandAddElementList>(ElementTypes);
	for (const FMassEntityHandle& Entity : Entities)
	{
		Command.Add(Entity);
	}

	EntityManager->FlushCommands();

	for (const FMassEntityHandle& Entity : Entities)
	{
		INFO("Entity should have FTestFragment_Int (original)");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestFragment_Int::StaticStruct()));
		INFO("Entity should have FTestFragment_Float (added)");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestFragment_Float::StaticStruct()));
		INFO("Entity should have TagA (added)");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestTag_A::StaticStruct()));
		INFO("Entity should have sparse (added)");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestFragment_SparseInt::StaticStruct()));
	}
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Commands::AddFragmentInstances::AllTypes", "[Mass][Commands][Debug]")
{
	constexpr int32 Count = 5;
	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(IntsArchetype, Count, Entities);

	// Add fragment with value + tag + sparse fragment + sparse tag in a single command
	for (const FMassEntityHandle& Entity : Entities)
	{
		EntityManager->Defer().PushCommand<FMassCommandAddFragmentInstances<FTestFragment_Float, FTestTag_A, FTestFragment_SparseInt, FTestTag_SparseA>>(
			Entity, FTestFragment_Float(2.5f), FTestTag_A(), FTestFragment_SparseInt(77), FTestTag_SparseA());
	}

	EntityManager->FlushCommands();

	for (const FMassEntityHandle& Entity : Entities)
	{
		INFO("Entity should have FTestFragment_Int (original)");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestFragment_Int::StaticStruct()));
		INFO("Entity should have FTestFragment_Float (added with value)");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestFragment_Float::StaticStruct()));
		INFO("Entity should have TagA (added)");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestTag_A::StaticStruct()));
		INFO("Entity should have SparseInt (added)");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestFragment_SparseInt::StaticStruct()));
		INFO("Entity should have SparseTagA (added)");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestTag_SparseA::StaticStruct()));

		const FMassEntityView EntityView(*EntityManager, Entity);
		INFO("Float fragment value should be 2.5f");
		CHECK(EntityView.GetFragmentData<FTestFragment_Float>().Value == 2.5f);
	}
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Commands::BuildEntity::AllTypes", "[Mass][Commands][Debug]")
{
	constexpr int32 Count = 5;
	TArray<FMassEntityHandle> Entities;
	Entities.Reserve(Count);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		Entities.Add(EntityManager->ReserveEntity());
	}

	// Build entity with fragment values + tag + sparse fragment + sparse tag
	for (const FMassEntityHandle& Entity : Entities)
	{
		EntityManager->Defer().PushCommand<FMassCommandBuildEntity<FTestFragment_Int, FTestFragment_Float, FTestTag_A, FTestFragment_SparseInt, FTestTag_SparseA>>(
			Entity, FTestFragment_Int(10), FTestFragment_Float(1.5f), FTestTag_A(), FTestFragment_SparseInt(88), FTestTag_SparseA());
	}

	EntityManager->FlushCommands();

	for (const FMassEntityHandle& Entity : Entities)
	{
		INFO("Entity should be valid");
		CHECK(EntityManager->IsEntityValid(Entity));
		INFO("Entity should have FTestFragment_Int");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestFragment_Int::StaticStruct()));
		INFO("Entity should have FTestFragment_Float");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestFragment_Float::StaticStruct()));
		INFO("Entity should have TagA");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestTag_A::StaticStruct()));
		INFO("Entity should have SparseInt");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestFragment_SparseInt::StaticStruct()));
		INFO("Entity should have SparseTagA");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestTag_SparseA::StaticStruct()));

		const FMassEntityView EntityView(*EntityManager, Entity);
		INFO("Int value should be 10");
		CHECK(EntityView.GetFragmentData<FTestFragment_Int>().Value == 10);
		INFO("Float value should be 1.5f");
		CHECK(EntityView.GetFragmentData<FTestFragment_Float>().Value == 1.5f);
	}
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Commands::AddFragmentInstancesWithSharedFragments::AllTypes", "[Mass][Commands][Debug]")
{
	constexpr int32 Count = 5;
	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(IntsArchetype, Count, Entities);

	const FTestConstSharedFragment_Int ConstSharedInstance(42);
	const FConstSharedStruct ConstSharedStruct = EntityManager->GetOrCreateConstSharedFragment(ConstSharedInstance);

	// Add fragment with value + tag + sparse fragment + sparse tag + shared value in one command
	for (const FMassEntityHandle& Entity : Entities)
	{
		FMassArchetypeSharedFragmentValues SharedValues;
		SharedValues.Add(ConstSharedStruct);
		EntityManager->Defer().PushCommand<FMassCommandAddFragmentInstancesWithSharedFragments<FMassArchetypeSharedFragmentValues, FTestFragment_Float, FTestTag_A, FTestFragment_SparseInt, FTestTag_SparseA>>(
			Entity, MoveTemp(SharedValues), FTestFragment_Float(3.14f), FTestTag_A(), FTestFragment_SparseInt(55), FTestTag_SparseA());
	}

	EntityManager->FlushCommands();

	for (const FMassEntityHandle& Entity : Entities)
	{
		INFO("Entity should have FTestFragment_Int (original)");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestFragment_Int::StaticStruct()));
		INFO("Entity should have FTestFragment_Float (added)");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestFragment_Float::StaticStruct()));
		INFO("Entity should have TagA (added)");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestTag_A::StaticStruct()));
		INFO("Entity should have SparseInt (added)");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestFragment_SparseInt::StaticStruct()));
		INFO("Entity should have SparseTagA (added)");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestTag_SparseA::StaticStruct()));
		INFO("Entity should have const shared");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestConstSharedFragment_Int::StaticStruct()));

		const FMassEntityView EntityView(*EntityManager, Entity);
		INFO("Float value should be 3.14f");
		CHECK(EntityView.GetFragmentData<FTestFragment_Float>().Value == 3.14f);
		INFO("Const shared value should be 42");
		CHECK(EntityView.GetConstSharedFragmentData<FTestConstSharedFragment_Int>().Value == 42);
	}
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Commands::BuildEntityWithSharedFragments::AllTypes", "[Mass][Commands][Debug]")
{
	constexpr int32 Count = 5;
	TArray<FMassEntityHandle> Entities;
	Entities.Reserve(Count);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		Entities.Add(EntityManager->ReserveEntity());
	}

	const FTestConstSharedFragment_Int ConstSharedInstance(99);
	const FConstSharedStruct ConstSharedStruct = EntityManager->GetOrCreateConstSharedFragment(ConstSharedInstance);

	// Build entity with fragment values + tag + sparse fragment + sparse tag + shared value
	for (const FMassEntityHandle& Entity : Entities)
	{
		FMassArchetypeSharedFragmentValues SharedValues;
		SharedValues.Add(ConstSharedStruct);
		EntityManager->Defer().PushCommand<FMassCommandBuildEntityWithSharedFragments<FMassArchetypeSharedFragmentValues, FTestFragment_Int, FTestTag_A, FTestFragment_SparseInt, FTestTag_SparseA>>(
			Entity, MoveTemp(SharedValues), FTestFragment_Int(7), FTestTag_A(), FTestFragment_SparseInt(33), FTestTag_SparseA());
	}

	EntityManager->FlushCommands();

	for (const FMassEntityHandle& Entity : Entities)
	{
		INFO("Entity should be valid");
		CHECK(EntityManager->IsEntityValid(Entity));
		INFO("Entity should have FTestFragment_Int");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestFragment_Int::StaticStruct()));
		INFO("Entity should have TagA");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestTag_A::StaticStruct()));
		INFO("Entity should have SparseInt");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestFragment_SparseInt::StaticStruct()));
		INFO("Entity should have SparseTagA");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestTag_SparseA::StaticStruct()));
		INFO("Entity should have const shared");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestConstSharedFragment_Int::StaticStruct()));

		const FMassEntityView EntityView(*EntityManager, Entity);
		INFO("Int value should be 7");
		CHECK(EntityView.GetFragmentData<FTestFragment_Int>().Value == 7);
		INFO("Const shared value should be 99");
		CHECK(EntityView.GetConstSharedFragmentData<FTestConstSharedFragment_Int>().Value == 99);
	}
}

//-----------------------------------------------------------------------------
// FMassCommandAddSparseFragmentInstances
// Bulk-add sparse fragments + per-entity payload via a single deferred command.
//-----------------------------------------------------------------------------

// One-payload-per-entity using the TConstArrayView Add overload (non-destructive caller arrays).
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Commands::AddSparseFragmentInstances::Basic", "[Mass][Commands][Debug]")
{
	constexpr int32 Count = 6;
	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(IntsArchetype, Count, Entities);

	TArray<FTestFragment_SparseInt> Payloads;
	Payloads.Reserve(Count);
	for (int32 i = 0; i < Count; ++i)
	{
		Payloads.Emplace(100 + i);
	}

	EntityManager->Defer().PushCommand<FMassCommandAddSparseFragmentInstances<FTestFragment_SparseInt>>(
		TConstArrayView<FMassEntityHandle>(Entities), TConstArrayView<FTestFragment_SparseInt>(Payloads));

	EntityManager->FlushCommands();

	for (int32 i = 0; i < Count; ++i)
	{
		FMassEntityView View(*EntityManager, Entities[i]);
		const FTestFragment_SparseInt* Fragment = View.GetSparseFragmentDataPtr<FTestFragment_SparseInt>();
		INFO(*FString::Printf(TEXT("Entity %d has the sparse fragment"), i));
		REQUIRE(Fragment != nullptr);
		INFO(*FString::Printf(TEXT("Entity %d's sparse value matches"), i));
		CHECK(Fragment->Value == 100 + i);
	}
}

// Mixed-already-present: some entities already carry the sparse fragment with a prior value.
// Per FTypePool::Add semantics the slot is overwritten, not double-counted.
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Commands::AddSparseFragmentInstances::MixedAlreadyPresent", "[Mass][Commands][Debug]")
{
	constexpr int32 Count = 6;
	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(IntsArchetype, Count, Entities);

	// Seed the first half with a prior sparse value via the same engine API (synchronous).
	const int32 PriorCount = Count / 2;
	TArray<FMassEntityHandle> PriorEntities(Entities.GetData(), PriorCount);
	TArray<FTestFragment_SparseInt> PriorPayloads;
	for (int32 i = 0; i < PriorCount; ++i)
	{
		PriorPayloads.Emplace(-1); // sentinel that must be overwritten
	}
	EntityManager->BatchAddSparseElementInstancesToEntities(PriorEntities, MoveTemp(PriorPayloads));

	// Now defer a bulk-add over the full set (mix of already-present and fresh).
	TArray<FTestFragment_SparseInt> Payloads;
	Payloads.Reserve(Count);
	for (int32 i = 0; i < Count; ++i)
	{
		Payloads.Emplace(500 + i);
	}

	EntityManager->Defer().PushCommand<FMassCommandAddSparseFragmentInstances<FTestFragment_SparseInt>>(
		TConstArrayView<FMassEntityHandle>(Entities), MoveTemp(Payloads));

	EntityManager->FlushCommands();

	for (int32 i = 0; i < Count; ++i)
	{
		FMassEntityView View(*EntityManager, Entities[i]);
		const FTestFragment_SparseInt* Fragment = View.GetSparseFragmentDataPtr<FTestFragment_SparseInt>();
		INFO(*FString::Printf(TEXT("Entity %d has the sparse fragment"), i));
		REQUIRE(Fragment != nullptr);
		INFO(*FString::Printf(TEXT("Entity %d's sparse value matches the latest write"), i));
		CHECK(Fragment->Value == 500 + i);
	}

	// Storage pool must have exactly one slot per entity - no double-counting on re-add.
	UE::Mass::FSparseElementsStorage& Storage = EntityManager->DebugGetSparseElementsStorage();
	INFO("Storage pool count equals entity count (no double-add)");
	CHECK(static_cast<int32>(Storage.GetNumElementsOfType<FTestFragment_SparseInt>()) == Count);
}

// Empty input: PushCommand of an empty pair must flush cleanly with no side effects.
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Commands::AddSparseFragmentInstances::Empty", "[Mass][Commands][Debug]")
{
	TArray<FMassEntityHandle> NoEntities;
	TArray<FTestFragment_SparseInt> NoPayloads;

	EntityManager->Defer().PushCommand<FMassCommandAddSparseFragmentInstances<FTestFragment_SparseInt>>(
		MoveTemp(NoEntities), MoveTemp(NoPayloads));

	EntityManager->FlushCommands();

	UE::Mass::FSparseElementsStorage& Storage = EntityManager->DebugGetSparseElementsStorage();
	INFO("No pool entries created for empty input");
	CHECK(static_cast<int32>(Storage.GetNumElementsOfType<FTestFragment_SparseInt>()) == 0);
}

// Cross-archetype: a single deferred command must group by archetype internally and keep
// payload entries paired with their original entity, exactly like the wrapped batch API.
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Commands::AddSparseFragmentInstances::CrossArchetype", "[Mass][Commands][Debug]")
{
	constexpr int32 NumPerArchetype = 4;

	TArray<FMassEntityHandle> IntsEntities;
	TArray<FMassEntityHandle> FloatsEntities;
	EntityManager->BatchCreateEntities(IntsArchetype, NumPerArchetype, IntsEntities);
	EntityManager->BatchCreateEntities(FloatsArchetype, NumPerArchetype, FloatsEntities);

	// Interleave to defeat any accidental archetype-order assumption inside the batch API.
	TArray<FMassEntityHandle> All;
	TArray<FTestFragment_SparseInt> Payloads;
	TArray<int32> ExpectedValues;
	for (int32 i = 0; i < NumPerArchetype; ++i)
	{
		All.Add(IntsEntities[i]);   Payloads.Emplace(1000 + i); ExpectedValues.Add(1000 + i);
		All.Add(FloatsEntities[i]); Payloads.Emplace(2000 + i); ExpectedValues.Add(2000 + i);
	}

	EntityManager->Defer().PushCommand<FMassCommandAddSparseFragmentInstances<FTestFragment_SparseInt>>(
		TConstArrayView<FMassEntityHandle>(All), MoveTemp(Payloads));

	EntityManager->FlushCommands();

	for (int32 i = 0; i < All.Num(); ++i)
	{
		FMassEntityView View(*EntityManager, All[i]);
		const FTestFragment_SparseInt* Fragment = View.GetSparseFragmentDataPtr<FTestFragment_SparseInt>();
		INFO(*FString::Printf(TEXT("Entity %d has the sparse fragment"), i));
		REQUIRE(Fragment != nullptr);
		INFO(*FString::Printf(TEXT("Entity %d's sparse value matches"), i));
		CHECK(Fragment->Value == ExpectedValues[i]);
	}
}

// Two PushCommand calls of the same type must coalesce into one command instance and dispatch a single
// BatchAddSparseElementInstancesToEntities call - confirming the cross-chunk batching contract.
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Commands::AddSparseFragmentInstances::Coalesce", "[Mass][Commands][Debug]")
{
	constexpr int32 NumA = 3;
	constexpr int32 NumB = 4;

	TArray<FMassEntityHandle> EntitiesA;
	TArray<FMassEntityHandle> EntitiesB;
	EntityManager->BatchCreateEntities(IntsArchetype, NumA, EntitiesA);
	EntityManager->BatchCreateEntities(FloatsArchetype, NumB, EntitiesB);

	TArray<FTestFragment_SparseInt> PayloadsA;
	for (int32 i = 0; i < NumA; ++i) { PayloadsA.Emplace(10 + i); }

	TArray<FTestFragment_SparseInt> PayloadsB;
	for (int32 i = 0; i < NumB; ++i) { PayloadsB.Emplace(20 + i); }

	EntityManager->Defer().PushCommand<FMassCommandAddSparseFragmentInstances<FTestFragment_SparseInt>>(
		TConstArrayView<FMassEntityHandle>(EntitiesA), MoveTemp(PayloadsA));
	EntityManager->Defer().PushCommand<FMassCommandAddSparseFragmentInstances<FTestFragment_SparseInt>>(
		TConstArrayView<FMassEntityHandle>(EntitiesB), MoveTemp(PayloadsB));

	EntityManager->FlushCommands();

	for (int32 i = 0; i < NumA; ++i)
	{
		FMassEntityView View(*EntityManager, EntitiesA[i]);
		const FTestFragment_SparseInt* Fragment = View.GetSparseFragmentDataPtr<FTestFragment_SparseInt>();
		INFO("A-side entity has the sparse fragment");
		REQUIRE(Fragment != nullptr);
		INFO("A-side value matches");
		CHECK(Fragment->Value == 10 + i);
	}
	for (int32 i = 0; i < NumB; ++i)
	{
		FMassEntityView View(*EntityManager, EntitiesB[i]);
		const FTestFragment_SparseInt* Fragment = View.GetSparseFragmentDataPtr<FTestFragment_SparseInt>();
		INFO("B-side entity has the sparse fragment");
		REQUIRE(Fragment != nullptr);
		INFO("B-side value matches");
		CHECK(Fragment->Value == 20 + i);
	}
}

// Move-both overload: both arrays surrendered as concrete TArray rvalues. Asserts the move path is actually
// selected (source arrays end up empty) and exercises both its move-assign branch (first push into an empty
// command) and its append branch (second, coalesced push).
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Commands::AddSparseFragmentInstances::MoveBoth", "[Mass][Commands][Debug]")
{
	constexpr int32 NumA = 3;
	constexpr int32 NumB = 2;

	TArray<FMassEntityHandle> EntitiesA;
	TArray<FMassEntityHandle> EntitiesB;
	EntityManager->BatchCreateEntities(IntsArchetype, NumA, EntitiesA);
	EntityManager->BatchCreateEntities(IntsArchetype, NumB, EntitiesB);

	// Keep handle copies for verification since the originals are moved away.
	const TArray<FMassEntityHandle> VerifyA = EntitiesA;
	const TArray<FMassEntityHandle> VerifyB = EntitiesB;

	TArray<FTestFragment_SparseInt> PayloadsA;
	for (int32 i = 0; i < NumA; ++i) { PayloadsA.Emplace(300 + i); }
	TArray<FTestFragment_SparseInt> PayloadsB;
	for (int32 i = 0; i < NumB; ++i) { PayloadsB.Emplace(400 + i); }

	// First push: move-assign branch (the command's arrays start empty).
	EntityManager->Defer().PushCommand<FMassCommandAddSparseFragmentInstances<FTestFragment_SparseInt>>(
		MoveTemp(EntitiesA), MoveTemp(PayloadsA));
	INFO("Entities A surrendered (moved-from, empty)");
	CHECK(EntitiesA.IsEmpty());
	INFO("Payloads A surrendered (moved-from, empty)");
	CHECK(PayloadsA.IsEmpty());

	// Second push of the same type: append branch (the coalesced command's arrays are now non-empty).
	EntityManager->Defer().PushCommand<FMassCommandAddSparseFragmentInstances<FTestFragment_SparseInt>>(
		MoveTemp(EntitiesB), MoveTemp(PayloadsB));
	INFO("Entities B surrendered (moved-from, empty)");
	CHECK(EntitiesB.IsEmpty());
	INFO("Payloads B surrendered (moved-from, empty)");
	CHECK(PayloadsB.IsEmpty());

	EntityManager->FlushCommands();

	for (int32 i = 0; i < NumA; ++i)
	{
		FMassEntityView View(*EntityManager, VerifyA[i]);
		const FTestFragment_SparseInt* Fragment = View.GetSparseFragmentDataPtr<FTestFragment_SparseInt>();
		INFO(*FString::Printf(TEXT("A entity %d has the sparse fragment"), i));
		REQUIRE(Fragment != nullptr);
		INFO(*FString::Printf(TEXT("A entity %d value matches"), i));
		CHECK(Fragment->Value == 300 + i);
	}
	for (int32 i = 0; i < NumB; ++i)
	{
		FMassEntityView View(*EntityManager, VerifyB[i]);
		const FTestFragment_SparseInt* Fragment = View.GetSparseFragmentDataPtr<FTestFragment_SparseInt>();
		INFO(*FString::Printf(TEXT("B entity %d has the sparse fragment"), i));
		REQUIRE(Fragment != nullptr);
		INFO(*FString::Printf(TEXT("B entity %d value matches"), i));
		CHECK(Fragment->Value == 400 + i);
	}
}

// View-entities + moved-payloads overload (the canonical chunk-iteration path). Entities come from a
// non-owned view; the payload array is surrendered. Asserts the payloads are moved (source ends up empty),
// guarding against a regression back to copying.
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Commands::AddSparseFragmentInstances::ViewMovePayload", "[Mass][Commands][Debug]")
{
	constexpr int32 Count = 4;
	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(IntsArchetype, Count, Entities);

	TArray<FTestFragment_SparseInt> Payloads;
	for (int32 i = 0; i < Count; ++i) { Payloads.Emplace(700 + i); }

	// View the entities (not moved - still valid for verification below), surrender the payloads.
	EntityManager->Defer().PushCommand<FMassCommandAddSparseFragmentInstances<FTestFragment_SparseInt>>(
		TConstArrayView<FMassEntityHandle>(Entities), MoveTemp(Payloads));
	INFO("Payloads surrendered (moved-from, empty) - proves move, not copy");
	CHECK(Payloads.IsEmpty());

	EntityManager->FlushCommands();

	for (int32 i = 0; i < Count; ++i)
	{
		FMassEntityView View(*EntityManager, Entities[i]);
		const FTestFragment_SparseInt* Fragment = View.GetSparseFragmentDataPtr<FTestFragment_SparseInt>();
		INFO(*FString::Printf(TEXT("Entity %d has the sparse fragment"), i));
		REQUIRE(Fragment != nullptr);
		INFO(*FString::Printf(TEXT("Entity %d value matches"), i));
		CHECK(Fragment->Value == 700 + i);
	}
}

// Single-entity (Entity, Payload) overload. Multiple single pushes coalesce into one batched command - one
// slot per entity, no per-push command instance.
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Commands::AddSparseFragmentInstances::SingleEntity", "[Mass][Commands][Debug]")
{
	constexpr int32 Count = 5;
	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(IntsArchetype, Count, Entities);

	for (int32 i = 0; i < Count; ++i)
	{
		EntityManager->Defer().PushCommand<FMassCommandAddSparseFragmentInstances<FTestFragment_SparseInt>>(
			Entities[i], FTestFragment_SparseInt(900 + i));
	}

	EntityManager->FlushCommands();

	for (int32 i = 0; i < Count; ++i)
	{
		FMassEntityView View(*EntityManager, Entities[i]);
		const FTestFragment_SparseInt* Fragment = View.GetSparseFragmentDataPtr<FTestFragment_SparseInt>();
		INFO(*FString::Printf(TEXT("Entity %d has the sparse fragment"), i));
		REQUIRE(Fragment != nullptr);
		INFO(*FString::Printf(TEXT("Entity %d value matches"), i));
		CHECK(Fragment->Value == 900 + i);
	}

	UE::Mass::FSparseElementsStorage& Storage = EntityManager->DebugGetSparseElementsStorage();
	INFO("Single pushes coalesced - one slot per entity");
	CHECK(static_cast<int32>(Storage.GetNumElementsOfType<FTestFragment_SparseInt>()) == Count);
}

// Invalid entity handles are filtered by the wrapped batch API (logged + skipped) while valid entities keep
// their correctly-paired payloads - the skip must not shift a payload onto a later valid entity. The skip
// emits a plain LogMass warning (not an ensure/check), scoped-suppressed below as intentional output.
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Commands::AddSparseFragmentInstances::InvalidHandleSkipped", "[Mass][Commands][Debug]")
{
	constexpr int32 Count = 4;
	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(IntsArchetype, Count, Entities);

	// Interleave an invalid handle in the middle so a mis-pairing would land its sentinel payload on a
	// real entity.
	TArray<FMassEntityHandle> Mixed;
	TArray<FTestFragment_SparseInt> Payloads;
	for (int32 i = 0; i < Count; ++i)
	{
		Mixed.Add(Entities[i]);
		Payloads.Emplace(1500 + i);
		if (i == 1)
		{
			Mixed.Add(FMassEntityHandle()); // invalid - must be skipped
			Payloads.Emplace(-999);          // its payload must be dropped with it, not shifted
		}
	}

	EntityManager->Defer().PushCommand<FMassCommandAddSparseFragmentInstances<FTestFragment_SparseInt>>(
		TConstArrayView<FMassEntityHandle>(Mixed), MoveTemp(Payloads));

	{
		// Flushing emits the invalid-handle LogMass Warning (the skip behavior under test)
		FExpectMassWarnings ExpectedInvalidHandleWarnings;
		EntityManager->FlushCommands();
	}

	for (int32 i = 0; i < Count; ++i)
	{
		FMassEntityView View(*EntityManager, Entities[i]);
		const FTestFragment_SparseInt* Fragment = View.GetSparseFragmentDataPtr<FTestFragment_SparseInt>();
		INFO(*FString::Printf(TEXT("Valid entity %d has the sparse fragment"), i));
		REQUIRE(Fragment != nullptr);
		INFO(*FString::Printf(TEXT("Valid entity %d kept its paired value"), i));
		CHECK(Fragment->Value == 1500 + i);
	}

	UE::Mass::FSparseElementsStorage& Storage = EntityManager->DebugGetSparseElementsStorage();
	INFO("Only valid entities produced slots (invalid skipped)");
	CHECK(static_cast<int32>(Storage.GetNumElementsOfType<FTestFragment_SparseInt>()) == Count);
}

// Duplicate handles within one command are folded (FoldDuplicates). The surviving slot value is unspecified
// by contract, so assert only the invariants: no crash, exactly one slot, value is one of the candidates.
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Commands::AddSparseFragmentInstances::DuplicateHandleFolded", "[Mass][Commands][Debug]")
{
	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(IntsArchetype, 1, Entities);
	const FMassEntityHandle Entity = Entities[0];

	TArray<FMassEntityHandle> Dupes = { Entity, Entity };
	TArray<FTestFragment_SparseInt> Payloads = { FTestFragment_SparseInt(11), FTestFragment_SparseInt(22) };

	EntityManager->Defer().PushCommand<FMassCommandAddSparseFragmentInstances<FTestFragment_SparseInt>>(
		TConstArrayView<FMassEntityHandle>(Dupes), MoveTemp(Payloads));

	EntityManager->FlushCommands();

	FMassEntityView View(*EntityManager, Entity);
	const FTestFragment_SparseInt* Fragment = View.GetSparseFragmentDataPtr<FTestFragment_SparseInt>();
	INFO("Entity has the sparse fragment");
	REQUIRE(Fragment != nullptr);
	INFO("Surviving value is one of the pushed candidates");
	CHECK((Fragment->Value == 11 || Fragment->Value == 22));

	UE::Mass::FSparseElementsStorage& Storage = EntityManager->DebugGetSparseElementsStorage();
	INFO("Exactly one slot despite duplicate handle");
	CHECK(static_cast<int32>(Storage.GetNumElementsOfType<FTestFragment_SparseInt>()) == 1);
}

// Reset cleanliness: a second batch pushed after a flush must not inherit any state from the first - the
// command's Payloads/TargetEntities are reset in lockstep between flushes.
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Commands::AddSparseFragmentInstances::ResetReuseAcrossFlushes", "[Mass][Commands][Debug]")
{
	constexpr int32 CountA = 3;
	constexpr int32 CountB = 2;

	TArray<FMassEntityHandle> EntitiesA;
	EntityManager->BatchCreateEntities(IntsArchetype, CountA, EntitiesA);
	TArray<FTestFragment_SparseInt> PayloadsA;
	for (int32 i = 0; i < CountA; ++i) { PayloadsA.Emplace(50 + i); }

	EntityManager->Defer().PushCommand<FMassCommandAddSparseFragmentInstances<FTestFragment_SparseInt>>(
		TConstArrayView<FMassEntityHandle>(EntitiesA), MoveTemp(PayloadsA));
	EntityManager->FlushCommands();

	// Second, independent batch after the first flush (different archetype and values).
	TArray<FMassEntityHandle> EntitiesB;
	EntityManager->BatchCreateEntities(FloatsArchetype, CountB, EntitiesB);
	TArray<FTestFragment_SparseInt> PayloadsB;
	for (int32 i = 0; i < CountB; ++i) { PayloadsB.Emplace(80 + i); }

	EntityManager->Defer().PushCommand<FMassCommandAddSparseFragmentInstances<FTestFragment_SparseInt>>(
		TConstArrayView<FMassEntityHandle>(EntitiesB), MoveTemp(PayloadsB));
	EntityManager->FlushCommands();

	for (int32 i = 0; i < CountA; ++i)
	{
		FMassEntityView View(*EntityManager, EntitiesA[i]);
		const FTestFragment_SparseInt* Fragment = View.GetSparseFragmentDataPtr<FTestFragment_SparseInt>();
		INFO(*FString::Printf(TEXT("A entity %d still has its fragment"), i));
		REQUIRE(Fragment != nullptr);
		INFO(*FString::Printf(TEXT("A entity %d value unchanged by second batch"), i));
		CHECK(Fragment->Value == 50 + i);
	}
	for (int32 i = 0; i < CountB; ++i)
	{
		FMassEntityView View(*EntityManager, EntitiesB[i]);
		const FTestFragment_SparseInt* Fragment = View.GetSparseFragmentDataPtr<FTestFragment_SparseInt>();
		INFO(*FString::Printf(TEXT("B entity %d has its fragment"), i));
		REQUIRE(Fragment != nullptr);
		INFO(*FString::Printf(TEXT("B entity %d value matches"), i));
		CHECK(Fragment->Value == 80 + i);
	}

	// Two distinct batches across two flushes - CountA + CountB total slots, no leakage or double-count.
	UE::Mass::FSparseElementsStorage& Storage = EntityManager->DebugGetSparseElementsStorage();
	INFO("Total slots equal sum of both independent batches");
	CHECK(static_cast<int32>(Storage.GetNumElementsOfType<FTestFragment_SparseInt>()) == CountA + CountB);
}

// All four Add overloads (single, copy-view, view-move, move-both) pushed into one coalesced command before a
// single flush. Confirms they share one TargetEntities/Payloads pair, stay in lockstep across the heterogeneous
// appends, and every per-entity value lands.
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Commands::AddSparseFragmentInstances::MixedOverloadCoalesce", "[Mass][Commands][Debug]")
{
	TArray<FMassEntityHandle> Verify;   // every entity, in push order
	TArray<int32> Expected;

	// 1) single-entity overload
	TArray<FMassEntityHandle> E1;
	EntityManager->BatchCreateEntities(IntsArchetype, 1, E1);
	EntityManager->Defer().PushCommand<FMassCommandAddSparseFragmentInstances<FTestFragment_SparseInt>>(E1[0], FTestFragment_SparseInt(10));
	Verify.Add(E1[0]); Expected.Add(10);

	// 2) copy-view overload (viewed entities, viewed payloads)
	TArray<FMassEntityHandle> E2;
	EntityManager->BatchCreateEntities(IntsArchetype, 2, E2);
	TArray<FTestFragment_SparseInt> P2; P2.Emplace(20); P2.Emplace(21);
	EntityManager->Defer().PushCommand<FMassCommandAddSparseFragmentInstances<FTestFragment_SparseInt>>(
		TConstArrayView<FMassEntityHandle>(E2), TConstArrayView<FTestFragment_SparseInt>(P2));
	Verify.Append(E2); Expected.Add(20); Expected.Add(21);

	// 3) view-move overload (viewed entities, moved payloads)
	TArray<FMassEntityHandle> E3;
	EntityManager->BatchCreateEntities(IntsArchetype, 2, E3);
	TArray<FTestFragment_SparseInt> P3; P3.Emplace(30); P3.Emplace(31);
	EntityManager->Defer().PushCommand<FMassCommandAddSparseFragmentInstances<FTestFragment_SparseInt>>(
		TConstArrayView<FMassEntityHandle>(E3), MoveTemp(P3));
	Verify.Append(E3); Expected.Add(30); Expected.Add(31);

	// 4) move-both overload (moved entities, moved payloads)
	TArray<FMassEntityHandle> E4;
	EntityManager->BatchCreateEntities(IntsArchetype, 2, E4);
	const TArray<FMassEntityHandle> VerifyE4 = E4;
	TArray<FTestFragment_SparseInt> P4; P4.Emplace(40); P4.Emplace(41);
	EntityManager->Defer().PushCommand<FMassCommandAddSparseFragmentInstances<FTestFragment_SparseInt>>(
		MoveTemp(E4), MoveTemp(P4));
	Verify.Append(VerifyE4); Expected.Add(40); Expected.Add(41);

	EntityManager->FlushCommands();

	for (int32 i = 0; i < Verify.Num(); ++i)
	{
		FMassEntityView View(*EntityManager, Verify[i]);
		const FTestFragment_SparseInt* Fragment = View.GetSparseFragmentDataPtr<FTestFragment_SparseInt>();
		INFO(*FString::Printf(TEXT("Entity %d has the sparse fragment"), i));
		REQUIRE(Fragment != nullptr);
		INFO(*FString::Printf(TEXT("Entity %d value matches"), i));
		CHECK(Fragment->Value == Expected[i]);
	}

	// One slot per entity - the four overloads coalesced into a single batched dispatch.
	UE::Mass::FSparseElementsStorage& Storage = EntityManager->DebugGetSparseElementsStorage();
	INFO("Storage pool count equals total entity count across all four overloads");
	CHECK(static_cast<int32>(Storage.GetNumElementsOfType<FTestFragment_SparseInt>()) == Verify.Num());
}

//----------------------------------------------------------------------//
// FMassCommandAddElements tests
//----------------------------------------------------------------------//
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Commands::AddElements::TemplatedMixedTypes", "[Mass][Commands][Debug]")
{
	constexpr int32 Count = 5;
	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(IntsArchetype, Count, Entities);

	// Add fragment + tag + sparse fragment in a single templated command
	for (const FMassEntityHandle& Entity : Entities)
	{
		EntityManager->Defer().PushCommand<FMassCommandAddElements<FTestFragment_Float, FTestTag_A, FTestFragment_SparseInt>>(Entity);
	}

	EntityManager->FlushCommands();

	for (const FMassEntityHandle& Entity : Entities)
	{
		INFO("Entity should still have FTestFragment_Int (original)");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestFragment_Int::StaticStruct()));
		INFO("Entity should have FTestFragment_Float");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestFragment_Float::StaticStruct()));
		INFO("Entity should have TagA");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestTag_A::StaticStruct()));
		INFO("Entity should have SparseInt");
		CHECK(EntityManager->DoesEntityHaveElement(Entity, FTestFragment_SparseInt::StaticStruct()));
	}
}

#endif // WITH_MASSENTITY_DEBUG

} // namespace UE::Mass::LLT

UE_ENABLE_OPTIMIZATION_SHIP
