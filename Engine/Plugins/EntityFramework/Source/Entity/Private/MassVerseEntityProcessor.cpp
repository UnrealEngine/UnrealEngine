// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassVerseEntityProcessor.h"
#include "Mass/ExecutionContext.h"
#include "EntityCommonFragments.h"
#include "Entity.h"
#include "EntityVerseAnalyticsSubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassVerseEntityProcessor)

UMassVerseEntityAdderProcessor::UMassVerseEntityAdderProcessor()
	: Query(*this)
{
	ObservedTypes.Add(FVerseEntityFragment::StaticStruct());
	ObservedOperations = EMassObservedOperationFlags::Add;
	ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::AllNetModes);
}

void UMassVerseEntityAdderProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	Query.AddRequirement<FVerseEntityFragment>(EMassFragmentAccess::ReadOnly);
}

void UMassVerseEntityAdderProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context)
{
	TMap<UObject*, int32> AddedArchetypeMap = {};
	Query.ForEachEntityChunk(Context, [&AddedArchetypeMap](FMassExecutionContext& Context)
	{
		const TConstArrayView<FVerseEntityFragment> TargetList = Context.GetFragmentView<FVerseEntityFragment>();

		for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
		{
			if (!TargetList[EntityIt].GetEntity())
			{
				continue;
			}
			
			AddedArchetypeMap.FindOrAdd(TargetList[EntityIt].GetEntity()->GetArchetype()) += 1;
		}
	});
	
	if (UEntityVerseAnalyticsSubsystem* AnalyticsSubsystem = UEntityVerseAnalyticsSubsystem::Get(GetWorld()))
	{
		AnalyticsSubsystem->AddedArchetypeInstance(AddedArchetypeMap);
	}
}

UMassVerseEntityRemoverProcessor::UMassVerseEntityRemoverProcessor()
	: Query(*this)
{
	ObservedTypes.Add(FVerseEntityFragment::StaticStruct());
	ObservedOperations = EMassObservedOperationFlags::Remove;
	ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::AllNetModes);
}

void UMassVerseEntityRemoverProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	Query.AddRequirement<FVerseEntityFragment>(EMassFragmentAccess::ReadOnly);
}

void UMassVerseEntityRemoverProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context)
{
	TMap<UObject*, int32> RemovedArchetypeMap = {};
	Query.ForEachEntityChunk(Context, [&RemovedArchetypeMap](FMassExecutionContext& Context)
	{
		const TConstArrayView<FVerseEntityFragment> TargetList = Context.GetFragmentView<FVerseEntityFragment>();

		for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
		{
			if (!TargetList[EntityIt].GetEntity())
			{
				continue;
			}
			
			RemovedArchetypeMap.FindOrAdd(TargetList[EntityIt].GetEntity()->GetArchetype()) += 1;
		}
	});
	
	if (UEntityVerseAnalyticsSubsystem* AnalyticsSubsystem = UEntityVerseAnalyticsSubsystem::Get(GetWorld()))
	{
		AnalyticsSubsystem->RemovedArchetypeInstance(RemovedArchetypeMap);
	}
}
