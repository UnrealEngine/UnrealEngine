// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Perception/AISense_Team.h"
#include "Perception/AIPerceptionSystem.h"
#include "Perception/AISenseEvent_Team.h"
#include "VisualLogger/VisualLogger.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AISense_Team)

//----------------------------------------------------------------------//
// 
//----------------------------------------------------------------------//
FAITeamStimulusEvent::FAITeamStimulusEvent(AActor* InBroadcaster, AActor* InEnemy, const FVector& InLastKnowLocation, float EventRange, float PassedInfoAge, float InStrength)
	: LastKnowLocation(InLastKnowLocation), RangeSq(FMath::Square(EventRange)), InformationAge(PassedInfoAge), Strength(InStrength), Broadcaster(InBroadcaster), Enemy(InEnemy)
{
	CacheBroadcastLocation();

	TeamIdentifier = FGenericTeamId::GetTeamIdentifier(InBroadcaster);
}

//----------------------------------------------------------------------//
// 
//----------------------------------------------------------------------//
UAISense_Team::UAISense_Team(const FObjectInitializer& ObjectInitializer) :
	Super(ObjectInitializer)
{
}

float UAISense_Team::Update()
{
	FScopedListenerContainerAccess ListenersAccess = GetListenersScoped();
	AIPerception::FListenerMap& ListenersMap = ListenersAccess.Get();
	
	for (AIPerception::FListenerMap::TIterator ListenerIt(ListenersMap); ListenerIt; ++ListenerIt)
	{
		FPerceptionListener& Listener = ListenerIt->Value;

		if (Listener.HasSense(GetSenseID()) == false)
		{
			// skip listeners not interested in this sense
			continue;
		}

		for (const FAITeamStimulusEvent& Event : RegisteredEvents)
		{
			// @todo implement some kind of TeamIdentifierType that would supply comparison operator 
			if (Listener.TeamIdentifier != Event.TeamIdentifier 
				|| FVector::DistSquared(Event.GetBroadcastLocation(), Listener.CachedLocation) > Event.RangeSq)
			{
				continue;
			}
			
			Listener.RegisterStimulus(Event.Enemy, FAIStimulus(*this, Event.Strength, Event.LastKnowLocation, Event.GetBroadcastLocation(), FAIStimulus::SensingSucceeded).SetStimulusAge(Event.InformationAge));
		}
	}

	RegisteredEvents.Reset();

	// return decides when next tick is going to happen
	return SuspendNextUpdate;
}

void UAISense_Team::RegisterEvent(const FAITeamStimulusEvent& Event)
{
	RegisteredEvents.Add(Event);

	RequestImmediateUpdate();
}

void UAISense_Team::RegisterWrappedEvent(UAISenseEvent& PerceptionEvent)
{
	const UAISenseEvent_Team* TeamEvent = Cast<UAISenseEvent_Team>(&PerceptionEvent);
	if (!ensureMsgf(TeamEvent, TEXT("%s routed to the team sense; only UAISenseEvent_Team reports the team sense's ID."), *PerceptionEvent.GetName()))
	{
		return;
	}

	// UAIPerceptionSystem::ReportEvent has already rejected incomplete events, and this covers native callers that skip it
	FString ReportError;
	if (!TeamEvent->CanBeReported(ReportError))
	{
		UE_VLOG_UELOGF(GetPerceptionSystem(), LogAIPerception, Warning, "%hs: dropping %ls", __FUNCTION__, *ReportError);
		return;
	}

	RegisterEvent(TeamEvent->GetTeamEvent());
}

