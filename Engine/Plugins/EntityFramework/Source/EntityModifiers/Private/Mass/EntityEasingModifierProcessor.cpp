// Copyright Epic Games, Inc. All Rights Reserved.

#include "Mass/EntityEasingModifierProcessor.h"

#include "MassExecutionContext.h"
#include "Verse.Verse.gen.h"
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

	const double SecondsSinceEpoch = verse::Verse::GetSecondsSinceEpoch();

	EntityQuery.ForEachEntityChunk(ExecutionContext,
		[SecondsSinceEpoch](FMassExecutionContext& Context)
		{
			TArrayView<FEntityEasingModifierFragment> ModifierFragments = Context.GetMutableFragmentView<FEntityEasingModifierFragment>();
			TConstArrayView<FEntityTimerFragment> TimerFragments = Context.GetFragmentView<FEntityTimerFragment>();

			for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
			{
				FEntityEasingModifierFragment& ModifierFragment = ModifierFragments[EntityIt];
				const FEntityTimerFragment& TimerFragment = TimerFragments[EntityIt];

				const double EaseOutStart = ((TimerFragment.EndTime + ModifierFragment.EaseOutOffset) - ModifierFragment.EaseOutDuration);
				const double EaseOutEnd = TimerFragment.EndTime + ModifierFragment.EaseOutOffset;

				Easing::EvaluateInOutEasing(
					SecondsSinceEpoch,
					ModifierFragment.EaseInStart, 
					ModifierFragment.EaseInEnd, 
					EaseOutStart, 
					EaseOutEnd, 
					ModifierFragment.CurrentInParameter, 
					ModifierFragment.CurrentOutParameter);
			}
		});
}