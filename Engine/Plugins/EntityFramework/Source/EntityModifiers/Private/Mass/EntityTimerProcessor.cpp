// Copyright Epic Games, Inc. All Rights Reserved.


#include "Mass/EntityTimerProcessor.h"
#include "IEntityTimerInterface.h"
#include "MassExecutionContext.h"
#include "Mass/EntityTimerFragment.h"
#include "Verse.Verse.gen.h"

UEntityTimerProcessor::UEntityTimerProcessor(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
	, EntityQuery(*this)
{
	bRequiresGameThreadExecution = false;
	ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::All);
}

void UEntityTimerProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddRequirement<FEntityTimerFragment>(EMassFragmentAccess::ReadOnly);
}

void UEntityTimerProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext)
{
	const UObject* EntityManagerOwner = ExecutionContext.GetEntityManagerChecked().GetOwner();
	check(EntityManagerOwner);
	
	const double SecondsSinceEpoch = verse::Verse::GetSecondsSinceEpoch();
	
	EntityQuery.ForEachEntityChunk(ExecutionContext,
		[SecondsSinceEpoch](FMassExecutionContext& Context)
		{
			TConstArrayView<FEntityTimerFragment> TimerFragments = Context.GetFragmentView<FEntityTimerFragment>();

			for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
			{
				const FEntityTimerFragment& TimerFragment = TimerFragments[EntityIt];

				if (!TimerFragment.bExpired && SecondsSinceEpoch > TimerFragment.EndTime)
				{
					Context.Defer().PushCommand<FMassDeferredSetCommand>(
						[WeakTimer = TimerFragment.Timer, EntityHandle = EntityIt.GetEntityHandle()](FMassEntityManager& DeferredEntityManager)
						{
							if (IEntityTimerInterface* Timer = WeakTimer.Get())
							{
								Timer->OnTimerCompleted();
								FEntityTimerFragment& Fragment = DeferredEntityManager.GetFragmentDataChecked<FEntityTimerFragment>(EntityHandle);
								Fragment.bExpired = true;
							}
						}
					);
				}
			}
		});
}