// Copyright Epic Games, Inc. All Rights Reserved.

#include "SceneGraphMassTestTypes.h"

#include "Entity.h"
#include "EntityCommonFragments.h"
#include "EntityMassHelper.h"
#include "Mass/ExecutionContext.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SceneGraphMassTestTypes)

UEntityMassSignalOnCreationTestProcessor::UEntityMassSignalOnCreationTestProcessor()
	: Query(*this)
{
	ObservedTypes.Add(FVerseEntityFragment::StaticStruct());
	ObservedOperations = EMassObservedOperationFlags::Add;
	ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::AllNetModes);

	// Test-only observer: never register through the global registry, the tests register an instance explicitly.
	bAutoRegisterWithObserverRegistry = false;
}

void UEntityMassSignalOnCreationTestProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	Query.AddRequirement<FVerseEntityFragment>(EMassFragmentAccess::ReadOnly);
}

void UEntityMassSignalOnCreationTestProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context)
{
	if (SignalToRaise.IsNone())
	{
		return;
	}

	int32 ObservedEntityCount = 0;
	Query.ForEachEntityChunk(Context, [&ObservedEntityCount](FMassExecutionContext& ChunkContext)
	{
		ObservedEntityCount += ChunkContext.GetEntities().Num();
	});

	// The signaled entity is supplied by the test rather than read from the observed FVerseEntityFragment,
	// whose back-pointer is still default-valued here on the synchronous build path this test drives
	// (initial values are applied after the creation observers; see the EntityToSignal member doc).
	// That only holds while a single entity is built per run, so fail loudly instead of miscounting deliveries.
	if (!ensureMsgf(ObservedEntityCount == 1
		, TEXT("%hs expects a single entity per observer run, got %d - see EntityToSignal"), __FUNCTION__, ObservedEntityCount))
	{
		return;
	}

	if (verse::entity* Entity = EntityToSignal.Get())
	{
		UE::SceneGraphAPI::Mass::Signal(Entity, SignalToRaise);
	}
}
