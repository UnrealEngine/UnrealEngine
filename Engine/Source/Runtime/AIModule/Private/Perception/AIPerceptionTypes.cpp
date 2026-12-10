// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Perception/AIPerceptionTypes.h"
#include "GameFramework/Actor.h"
#include "Perception/AIPerceptionObserverInterface.h"
#include "Perception/AIPerceptionSystem.h"
#include "Perception/AISense.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AIPerceptionTypes)

template<>
FAISenseCounter FAINamedID<FAISenseCounter>::Counter = FAISenseCounter();

template<>
FPerceptionListenerCounter FAIGenericID<FPerceptionListenerCounter>::Counter = FPerceptionListenerCounter();

//----------------------------------------------------------------------//
// FAIStimulus
//----------------------------------------------------------------------//

// mind that this needs to be > 0 since checks are done if Age < FAIStimulus::NeverHappenedAge
// @todo maybe should be a function (IsValidAge)
const float FAIStimulus::NeverHappenedAge = FLT_MAX;

FAIStimulus::FAIStimulus(const UAISense& Sense, float StimulusStrength, const FVector& InStimulusLocation, const FVector& InReceiverLocation, FResult Result, FName InStimulusTag)
	: Age(0.f)
	, ExpirationAge(FAIStimulus::NeverHappenedAge)
	, Strength(Result == SensingSucceeded ? StimulusStrength : -1.f)
	, StimulusLocation(InStimulusLocation)
	, ReceiverLocation(InReceiverLocation)
	, Tag(InStimulusTag)
	, bWantsToNotifyOnlyOnValueChange(Sense.WantsUpdateOnlyOnPerceptionValueChange())
	, bSuccessfullySensed(Result == SensingSucceeded)
	, bExpired(false)
{
	Type = Sense.GetSenseID();
}

#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
FString FAIStimulus::GetDebugDescription() const
{
	if (IsValid() == false)
	{
		return TEXT("Uninitialized");
	}
	
	if (bExpired)
	{
		return FString::Printf(TEXT("%s Expired"), *Type.Name.ToString());
	}

	return FString::Printf(TEXT("%s %s %.1fs ago at %s")
		, *Type.Name.ToString()
		, bSuccessfullySensed ? TEXT("+") : TEXT("-")
		, Age
		, *StimulusLocation.ToString()
	);
}
#endif // !(UE_BUILD_SHIPPING || UE_BUILD_TEST)

//----------------------------------------------------------------------//
// FPerceptionListener
//----------------------------------------------------------------------//
const FPerceptionListener FPerceptionListener::NullListener;

FPerceptionListener::FPerceptionListener()
	: CachedLocation(FVector::ZeroVector)
	, CachedDirection(FVector::UpVector)
	, bHasStimulusToProcess(false)
	, bPendingRemoval(false)
	, ListenerID(FPerceptionListenerID::InvalidID())
{

}

FPerceptionListener::FPerceptionListener(TNotNull<IAIPerceptionObserverInterface*> InListener)
	: Listener(NotNullGet(InListener))
	, CachedLocation(FVector::ZeroVector)
	, CachedDirection(FVector::UpVector)
	, bHasStimulusToProcess(false)
	, bPendingRemoval(false)
	, ListenerID(FPerceptionListenerID::InvalidID())
{
	UpdateListenerProperties(InListener);
	ListenerID = InListener->GetListenerId();
}

void FPerceptionListener::CacheLocation()
{
	if (Listener.IsValid())
	{
		Listener->GetLocationAndDirection(CachedLocation, CachedDirection);
	}
}

void FPerceptionListener::UpdateListenerProperties(TNotNull<IAIPerceptionObserverInterface*> InListener)
{
	verify(NotNullGet(InListener) == Listener.Get());

	// using InListener rather then Listener to avoid slight overhead of TWeakObjectPtr
	TeamIdentifier = InListener->GetTeamIdentifier();
	Filter = InListener->GetPerceptionFilter();
}

void FPerceptionListener::RegisterStimulus(const FPerceptionTarget& Source, const FAIStimulus& Stimulus)
{
	// Drop stimuli flagged for deferred removal: ProcessStimuli skips this entry, so anything queued now
	// never drains and would resurface against a later registration of the same component.
	if (IsPendingRemoval())
	{
		UE_LOGF(LogAIPerception, VeryVerbose, "FPerceptionListener::RegisterStimulus: dropping stimulus for listener '%ls' - pending deferred removal.", *GetBodyActorName().ToString());
		return;
	}

	IAIPerceptionObserverInterface* PerceptionObserverInterface = Listener.Get();
	if (!ensureMsgf(PerceptionObserverInterface != nullptr,
		TEXT("Listener %u lost its observer without unregistering; stimulus dropped."), GetListenerID().Index))
	{
		return;
	}

	bHasStimulusToProcess = true;
	PerceptionObserverInterface->RegisterStimulus(Source, Stimulus);
}

void FPerceptionListener::RegisterStimulus(AActor* Source, const FAIStimulus& Stimulus)
{
	RegisterStimulus(FPerceptionTarget::Make(Source), Stimulus);
}

void FPerceptionListener::ProcessStimuli()
{
	ensure(bHasStimulusToProcess);

	IAIPerceptionObserverInterface* PerceptionObserverInterface = Listener.Get();
	if (ensureMsgf(PerceptionObserverInterface != nullptr,
		TEXT("Listener %u lost its observer without unregistering; queued stimuli are dropped."), GetListenerID().Index))
	{
		PerceptionObserverInterface->ProcessStimuli();
	}

	bHasStimulusToProcess = false;
}

FName FPerceptionListener::GetBodyActorName() const
{
	const AActor* OwnerActor = GetBodyActor();
	return OwnerActor ? OwnerActor->GetFName() : NAME_None;
}

uint32 FPerceptionListener::GetBodyActorUniqueID() const
{
	const AActor* OwnerActor = GetBodyActor();
	return OwnerActor ? OwnerActor->GetUniqueID() : FAISystem::InvalidUnsignedID;
}

const AActor* FPerceptionListener::GetBodyActor() const
{
	const IAIPerceptionObserverInterface* PercComponent = Listener.Get();
	return PercComponent ? PercComponent->GetSelfAsTarget().GetActor() : nullptr;
}

void FPerceptionListener::AddLineOfSightExclusions(FCollisionQueryParams& OutParams) const
{
	if (const IAIPerceptionObserverInterface* PercComponent = Listener.Get())
	{
		PercComponent->AddLineOfSightExclusions(OutParams);
	}
}

const IGenericTeamAgentInterface* FPerceptionListener::GetTeamAgent() const
{
	const IAIPerceptionObserverInterface* Observer = Listener.Get();
	return Observer ? Observer->GetTeamAgent() : nullptr;
}


