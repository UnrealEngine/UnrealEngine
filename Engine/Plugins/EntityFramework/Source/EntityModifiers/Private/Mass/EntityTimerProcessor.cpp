// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.


#include "Mass/EntityTimerProcessor.h"
#include "IEntityTimerInterface.h"
#include "Mass/ExecutionContext.h"
#include "Engine/World.h"
#include "Mass/EntityTimerFragment.h"
#include "Verse.h"

static bool bUseWorldTimeForEntityTimers = false;
static FAutoConsoleVariableRef CVarUseWorldTimeForEntityTimers(
	TEXT("Entity.Modifiers.UseWorldTimeForEntityTimers"),
	bUseWorldTimeForEntityTimers,
	TEXT("If true, then use world time rather than GetSecondsSinceEpoch for timers."),
	ECVF_Default);

UEntityTimerProcessor::UEntityTimerProcessor(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
	, EntityQuery(*this)
{
	bRequiresGameThreadExecution = false;
	ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::All);
}

void UEntityTimerProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddRequirement<FEntityTimerFragment>(EMassFragmentAccess::ReadWrite);
}

double UEntityTimerProcessor::GetClockTime(TNotNull<UWorld*> InWorld)
{
	if (bUseWorldTimeForEntityTimers)
	{
		return InWorld->GetRealTimeSeconds();
	}
	return verse::Verse::GetSecondsSinceEpoch();
}

void UEntityTimerProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext)
{
	const UObject* EntityManagerOwner = ExecutionContext.GetEntityManagerChecked().GetOwner();
	check(EntityManagerOwner);
	
	const double ClockTime = GetClockTime(GetWorld());
	
	EntityQuery.ForEachEntityChunk(ExecutionContext,
		[ClockTime](FMassExecutionContext& Context)
		{
			TArrayView<FEntityTimerFragment> TimerFragments = Context.GetMutableFragmentView<FEntityTimerFragment>();

			for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
			{
				FEntityTimerFragment& TimerFragment = TimerFragments[EntityIt];

				if (TimerFragment.State == FEntityTimerFragment::EState::Playing)
				{
					const double DeltaTime = ClockTime - TimerFragment.PreviousClockTime; 
					const double PreviousTime = TimerFragment.CurrentTime;
					double CurrentTime = TimerFragment.CurrentTime + DeltaTime;

					bool bIsPassedLastEvent = true;
					bool bIsPassedLoopEvent = false;
					double LoopEventTime = 0.0;
					TArray<FName, TFixedAllocator<FEntityTimerFragment::MaxEvents>> EventsToFire;
					for (const FEntityTimerFragment::FEvent& Event : TimerFragment.Events)
					{
						const double EventTime = Event.Time;
						if (!Event.EventName.IsNone())
						{
							// Check if this event should be called
							if (PreviousTime <= EventTime && CurrentTime > EventTime)
							{
								EventsToFire.Add(Event.EventName);
								if (Event.EventName == IEntityTimerInterface::LoopEvent)
								{
									bIsPassedLoopEvent = true;
									LoopEventTime = EventTime;
								}
							}
						}

						// See if we still have events to call
						if (CurrentTime < EventTime)
						{
							bIsPassedLastEvent = false;
						}
					}

					if (bIsPassedLoopEvent && TimerFragment.bIsLooping)
					{
						CurrentTime = CurrentTime - LoopEventTime;
					}
					else if (bIsPassedLastEvent)
					{
						TimerFragment.Stop();
					}

					TimerFragment.CurrentTime = CurrentTime;
					TimerFragment.PreviousClockTime = ClockTime;

					Context.Defer().PushCommand<FMassDeferredSetCommand>(
						[WeakTimer = TimerFragment.Timer, EntityHandle = EntityIt.GetEntityHandle(), EventsToFire = MoveTemp(EventsToFire)](FMassEntityManager& DeferredEntityManager)
						{
							if (IEntityTimerInterface* Timer = WeakTimer.Get())
							{
								for (FName Event : EventsToFire)
								{
									Timer->OnTimerEvent(Event);
								}
							}
						}
					);
				}
				else
				{
					TimerFragment.PreviousClockTime = ClockTime;
				}
			}
		});
}