// Copyright Epic Games, Inc. All Rights Reserved.

#include "Mass/EntitySkeletonModifierSystemDestructor.h"

#include "Mass/EntitySkeletonModifierSystemFragment.h"
#include "Mass/ExecutionContext.h"
#include "Module/SystemReference.h"

UEntitySkeletonModifierSystemDestructor::UEntitySkeletonModifierSystemDestructor(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
	, EntityQuery(*this)
{
	ObservedTypes.Add(FEntitySkeletonModifierSystemFragment::StaticStruct());
	ObservedOperations = EMassObservedOperationFlags::Remove;
	ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::All);
	ProcessingPhase = EMassProcessingPhase::FrameEnd;
	bRequiresGameThreadExecution = true;
}

void UEntitySkeletonModifierSystemDestructor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddRequirement<FEntitySkeletonModifierSystemFragment>(EMassFragmentAccess::ReadWrite);
}

void UEntitySkeletonModifierSystemDestructor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context)
{
	EntityQuery.ForEachEntityChunk(Context, [](FMassExecutionContext& Context)
	{
		TArrayView<FEntitySkeletonModifierSystemFragment> SystemFragments = Context.GetMutableFragmentView<FEntitySkeletonModifierSystemFragment>();
		for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
		{
			FEntitySkeletonModifierSystemFragment& SystemFragment = SystemFragments[EntityIt];
			SystemFragment.DestroySystem();
		}
	});
}
