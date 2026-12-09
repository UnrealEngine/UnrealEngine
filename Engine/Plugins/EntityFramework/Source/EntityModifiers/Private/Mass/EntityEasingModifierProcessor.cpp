// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Mass/EntityEasingModifierProcessor.h"

#include "IEntityTimerInterface.h"
#include "Mass/ExecutionContext.h"
#include "Verse.h"
#include "Mass/EntityEasingModifierFragment.h"
#include "Mass/EntityTimerFragment.h"
#include "Mass/EntityTimerProcessor.h"

namespace Easing
{
	static void EvaluateInOutEasing(double InCurrentWorldTime, double InEaseInStart, double InEaseInEnd, double InEaseOutStart, double InEaseOutEnd, float& OutInParameter, float& OutOutParameter)
	{
		if (InCurrentWorldTime < InEaseInStart)
		{
			OutInParameter = 0.0f;
		}
		else if (InCurrentWorldTime >= InEaseInStart && InCurrentWorldTime < InEaseInEnd)
		{
			OutInParameter = static_cast<float>((InCurrentWorldTime - InEaseInStart) / (InEaseInEnd - InEaseInStart));
		}
		else
		{
			OutInParameter = 1.0f;
		}

		if (InCurrentWorldTime < InEaseOutStart)
		{
			OutOutParameter = 1.0f;
		}
		else if(InCurrentWorldTime >= InEaseOutStart && InCurrentWorldTime < InEaseOutEnd)
		{
			OutOutParameter = 1.0f - static_cast<float>(((InCurrentWorldTime - InEaseOutStart) / (InEaseOutEnd - InEaseOutStart)));
		}
		else
		{
			OutOutParameter = 0.0f;
		}
	}
}

UEntityEasingModifierProcessor::UEntityEasingModifierProcessor(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
	, EntityQuery(*this)
{
	bRequiresGameThreadExecution = false;
	ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::All);
	ExecutionOrder.ExecuteAfter.Add(UEntityTimerProcessor::StaticClass()->GetFName());
}

void UEntityEasingModifierProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddRequirement<FEntityEasingModifierFragment>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddRequirement<FEntityTimerFragment>(EMassFragmentAccess::ReadOnly);
}

void UEntityEasingModifierProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext)
{
	const UObject* EntityManagerOwner = ExecutionContext.GetEntityManagerChecked().GetOwner();
	check(EntityManagerOwner);

	EntityQuery.ForEachEntityChunk(ExecutionContext,
		[](FMassExecutionContext& Context)
		{
			TArrayView<FEntityEasingModifierFragment> ModifierFragments = Context.GetMutableFragmentView<FEntityEasingModifierFragment>();
			TConstArrayView<FEntityTimerFragment> TimerFragments = Context.GetFragmentView<FEntityTimerFragment>();

			for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
			{
				FEntityEasingModifierFragment& ModifierFragment = ModifierFragments[EntityIt];
				const FEntityTimerFragment& TimerFragment = TimerFragments[EntityIt];

				const double CurrentTime = TimerFragment.CurrentTime;

				Easing::EvaluateInOutEasing(
					CurrentTime,
					ModifierFragment.EaseInStart, 
					ModifierFragment.EaseInEnd, 
					ModifierFragment.EaseOutStart, 
					ModifierFragment.EaseOutEnd, 
					ModifierFragment.CurrentInParameter, 
					ModifierFragment.CurrentOutParameter);

				// Callback our various events, in fixed order (EaseInStart, EaseInEnd, EaseOutEvent, PostEaseOutEvent)
				// depending on the progress of time
				TArray<FName, TInlineAllocator<4>> EventsToFire;

				if (ModifierFragment.PreviousTime <= ModifierFragment.EaseInStart &&
					CurrentTime > ModifierFragment.EaseInStart)
				{
					EventsToFire.Add(FEntityEasingModifierFragment::EaseInEvent);
				}

				if (ModifierFragment.PreviousTime <= ModifierFragment.EaseInEnd &&
					CurrentTime > ModifierFragment.EaseInEnd)
				{
					EventsToFire.Add(FEntityEasingModifierFragment::PostEaseInEvent);
				}

				if (ModifierFragment.PreviousTime <= ModifierFragment.EaseOutStart &&
					CurrentTime > ModifierFragment.EaseOutStart)
				{
					EventsToFire.Add(FEntityEasingModifierFragment::EaseOutEvent);
				}

				if (ModifierFragment.PreviousTime <= ModifierFragment.EaseOutEnd &&
					CurrentTime > ModifierFragment.EaseOutEnd)
				{
					EventsToFire.Add(FEntityEasingModifierFragment::PostEaseOutEvent);
				}

				ModifierFragment.PreviousTime = CurrentTime;

				if (EventsToFire.Num() > 0)
				{
					Context.Defer().PushCommand<FMassDeferredSetCommand>(
						[WeakTimer = TimerFragment.Timer, EntityHandle = EntityIt.GetEntityHandle(), EventsToFire = MoveTemp(EventsToFire)](FMassEntityManager& DeferredEntityManager)
						{
							if (IEntityTimerInterface* Timer = WeakTimer.Get())
							{
								for (FName EventToFire : EventsToFire)
								{
									Timer->OnTimerEvent(EventToFire);
								}
							}
						});
				}
			}
		});
}