// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntitySkeletonEasingModifierUAFProcessor.h"

#include "EntitySkeletonEasingModifierUAFFragment.h"
#include "MassExecutionContext.h"
#include "Easing/EntitySkeletonEasingModifierImpl.h"
#include "Easing/UAFEntitySkeletonEasingModifierInput.h"
#include "Mass/EntityEasingModifierSampledEasingProcessor.h"
#include "Mass/EntityEasingModifierSampledEasingFragment.h"

UEntitySkeletonEasingModifierUAFProcessor::UEntitySkeletonEasingModifierUAFProcessor(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
	, EntityQuery(*this)
{
	bRequiresGameThreadExecution = false;
	ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::All);
	ExecutionOrder.ExecuteAfter.Add(UEntityEasingModifierSampledEasingProcessor::StaticClass()->GetFName());
}

void UEntitySkeletonEasingModifierUAFProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddRequirement<FEntityEasingModifierSampledEasingFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FEntitySkeletonEasingModifierUAFFragment>(EMassFragmentAccess::ReadOnly);
}

void UEntitySkeletonEasingModifierUAFProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext)
{
	const UObject* EntityManagerOwner = ExecutionContext.GetEntityManagerChecked().GetOwner();
	check(EntityManagerOwner);

	EntityQuery.ForEachEntityChunk(ExecutionContext,
		[this](FMassExecutionContext& Context)
		{
			TConstArrayView<FEntityEasingModifierSampledEasingFragment> EasingFragments = Context.GetFragmentView<FEntityEasingModifierSampledEasingFragment>();
			TConstArrayView<FEntitySkeletonEasingModifierUAFFragment> SkeletonEasingFragments = Context.GetFragmentView<FEntitySkeletonEasingModifierUAFFragment>();
			for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
			{
				const FEntityEasingModifierSampledEasingFragment& EasingFragment = EasingFragments[EntityIt];
				const FEntitySkeletonEasingModifierUAFFragment& SkeletonEasingFragment = SkeletonEasingFragments[EntityIt];

				SkeletonEasingFragment.GraphReference.QueueTask([CurrentParameter = EasingFragment.Result](const UE::UAF::FInstanceTaskContext& InContext)
				{
					ensure(InContext.AccessVariablesStruct<FUAFEntitySkeletonEasingModifierInput>([CurrentParameter](FUAFEntitySkeletonEasingModifierInput& InEasingModifierInput)
					{
						InEasingModifierInput.TargetInputWeight = CurrentParameter;
					}));
				});
			}
		});
}