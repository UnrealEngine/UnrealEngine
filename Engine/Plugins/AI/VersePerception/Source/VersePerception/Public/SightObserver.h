// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Perception/AIPerceptionObserverInterface.h"
#include "Perception/AIPerceptionTypes.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "SightObserver.generated.h"

class AActor;
class USightPerceivable;
class USightDetectorConfig;

namespace verse
{
	class component;
	class entity;
}

/** Represents one sight_detector_component to UAISense_Sight as a listener. */
UCLASS(MinimalAPI)
class USightObserver : public UObject, public IAIPerceptionObserverInterface
{
	GENERATED_BODY()

public:
	/** Binds this proxy to its detector. InSightSenseID must be the live sense instance's id, not the config's Implementation class id. */
	void Initialize(verse::component* InDetector, FAISenseID InSightSenseID);

	/** Points this listener at a different sense instance. The config is unchanged. */
	void AdoptSense(FAISenseID InSightSenseID);

	/** Delivers Inactive for every target this listener believes it can see. Candidates supplies the authored emitters, since the set holds only ids; actor sightings close against their recorded stand-ins. */
	void CloseAllSightings(TConstArrayView<TObjectPtr<USightPerceivable>> Candidates);

	/** The detector this proxy represents, or null once it has been destroyed. */
	VERSEPERCEPTION_API verse::component* GetDetectorComponent() const;

	/** The entity the detector is attached to, or null. The target side uses it to discount the observer's own bodies as occluders. */
	VERSEPERCEPTION_API verse::entity* GetDetectorEntity() const;

	/** Outcome of asking the subscribers about an emitter. */
	enum class EFilterVerdict : uint8
	{
		/** At least one subscriber's filter accepts. */
		Accepted,
		/** Every subscriber's filter rejects. */
		Rejected,
		/** The filters could not be evaluated, so this query has no opinion either way. */
		Indeterminate,
	};

	/** Whether any subscriber's filter accepts a detection of Emitter. Also reconciles each subscriber against its own filter. */
	VERSEPERCEPTION_API EFilterVerdict AnySubscriberAccepts(verse::component* Emitter) const;

	//~ Begin IAIPerceptionObserverInterface
	VERSEPERCEPTION_API virtual void GetLocationAndDirection(FVector& Location, FVector& Direction) const override;
	VERSEPERCEPTION_API virtual FPerceptionTarget GetSelfAsTarget() const override;
	VERSEPERCEPTION_API virtual void AddLineOfSightExclusions(FCollisionQueryParams& OutParams) const override;
	VERSEPERCEPTION_API virtual FPerceptionChannelAllowList GetPerceptionFilter() const override;
	VERSEPERCEPTION_API virtual FGenericTeamId GetTeamIdentifier() const override;
	VERSEPERCEPTION_API virtual const IGenericTeamAgentInterface* GetTeamAgent() const override;
	VERSEPERCEPTION_API virtual FPerceptionListenerID GetListenerId() const override;
	VERSEPERCEPTION_API virtual const UAISenseConfig* GetSenseConfig(const FAISenseID& SenseID) const override;
	VERSEPERCEPTION_API virtual bool WantsPerceptionTarget(const FPerceptionTarget& Target) const override;
	VERSEPERCEPTION_API virtual void RegisterStimulus(const FPerceptionTarget& Source, const FAIStimulus& Stimulus) override;
	VERSEPERCEPTION_API virtual void ProcessStimuli() override;
	VERSEPERCEPTION_API virtual bool AgeStimuli(const float ConstPerceptionAgingRate) override;
	VERSEPERCEPTION_API virtual void StoreListenerId(const FPerceptionListenerID InListenerId) override;
	//~ End IAIPerceptionObserverInterface

private:
	/** The detector component. Weak; the registry decides how long the detector lives. */
	TWeakObjectPtr<verse::component> Detector;

	/** Sight configuration published to the sense. Owned outright, so reflected to keep it alive. */
	UPROPERTY(Transient)
	TObjectPtr<USightDetectorConfig> SenseConfig;

	/** Whether a re-digest is already booked, so a cone left changed for several ticks only books one. */
	mutable bool bListenerUpdatePending = false;

	/** Whether a filter that cannot run transactionally has been reported, so a persistent one logs once. */
	mutable bool bLoggedFilterLanguageAbort = false;

	/** Actor the detector is mounted on, if any. */
	mutable TWeakObjectPtr<AActor> CachedBodyActor;

	/** Last position the detector actually resolved to. Reported when a close has to go out without one. */
	mutable FVector LastKnownLocation = FVector::ZeroVector;

	/** Id the perception system assigned to this listener when it registered. */
	FPerceptionListenerID ListenerId;

	/** Id of the sight sense this observer listens on; see Initialize. */
	FAISenseID SightSenseID = FAISenseID::InvalidID();

	/** Targets already reported as seen. The sense reports every successful query, so this collapses a repeated "still visible" into one Active. */
	TSet<FPerceptionTargetId> SightedTargets;

	/** Stand-in emitter for each actor in SightedTargets, kept because the actor's entity may be gone by the time its loss is reported. */
	TMap<FPerceptionTargetId, TWeakObjectPtr<verse::component>> SightedActorEmitters;

	/** The interop entity a plain actor target is reported as, or null if Target is not an actor with one or already has an emitter of its own. */
	verse::entity* ResolveActorTargetEntity(const FPerceptionTarget& Target) const;

	/** Outcome of one delivery attempt into Verse. */
	enum class EDispatchResult : uint8
	{
		/** Settled: OnSightChange ran, or it aborted deterministically. */
		Delivered,
		/** The detector or emitter cannot be resolved, so no later query can deliver this transition. */
		Unresolvable,
		/** Not deliverable now but it may be later, so the transition is left unsettled. Gained sight is retried on the next query; lost sight is consumed, since the sense reports it only once. */
		Deferred,
	};

	/** Delivers one transition into the detector's Verse dispatch queue. */
	EDispatchResult DispatchToVerse(verse::component* EmitterComponent, bool bVisible) const;

	/** Asks the perception system to re-digest this listener next tick; the caller runs inside its listener pass. */
	void RequestListenerUpdate() const;
};
