// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SightObserver.h"

#include "ActorEntitySubsystem.h"
#include "AutoRTFM.h"
#include "CollisionQueryParams.h"
#include "Component.h"
#include "Engine/World.h"
#include "Entity.h"
#include "GameFramework/Actor.h"
#include "Perception.sense_detection_state.gen.h"
#include "SightPerceptionComponents.h"
#include "Perception/AIPerceptionSystem.h"
#include "Perception/AISense_Sight.h"
#include "SightDetectorConfig.h"
#include "SightPerceivable.h"
#include "SightProxyRegistry.h"
#include "SimulationEntity.h"
#include "SpatialMath/Vector3.h"
#include "TimerManager.h"
#include "TransformEntityComponent.h"
#include "VersePerceptionTrace.h"

DEFINE_LOG_CATEGORY_STATIC(LogSightObserver, Log, All);

void USightObserver::Initialize(verse::component* InDetector, FAISenseID InSightSenseID)
{
	Detector = InDetector;
	SightSenseID = InSightSenseID;
	SenseConfig = NewObject<USightDetectorConfig>(this);
	SenseConfig->Initialize(InDetector);
}

void USightObserver::AdoptSense(FAISenseID InSightSenseID)
{
	SightSenseID = InSightSenseID;
}

void USightObserver::CloseAllSightings(TConstArrayView<TObjectPtr<USightPerceivable>> Candidates)
{
	if (SightedTargets.IsEmpty())
	{
		return;
	}

	for (const TObjectPtr<USightPerceivable>& Candidate : Candidates)
	{
		USightPerceivable* Perceivable = Candidate;
		if (!Perceivable)
		{
			continue;
		}

		const FPerceptionTargetId TargetId = FPerceptionTarget::Make(Perceivable).GetId();
		if (!SightedTargets.Contains(TargetId))
		{
			continue;
		}

		if (DispatchToVerse(Perceivable->GetEmitterComponent(), /*bVisible*/ false) != EDispatchResult::Delivered)
		{
			// Dropped either way. The subscription's own Delivered record absorbs a repeated Active.
			UE_LOGF(LogSightObserver, Warning,
				"Sight detector %ls: could not close a sighting across a sense change; Verse keeps this "
				"emitter Active until it is seen again.",
				*GetName());
		}

		SightedTargets.Remove(TargetId);
	}

	// Actor sightings have no candidate to match, so each closes against the stand-in it was reported through.
	for (const TPair<FPerceptionTargetId, TWeakObjectPtr<verse::component>>& Sighted : SightedActorEmitters)
	{
		// A stand-in that is gone has no Verse state left to close.
		verse::component* Emitter = Sighted.Value.Get();
		if (Emitter && DispatchToVerse(Emitter, /*bVisible*/ false) != EDispatchResult::Delivered)
		{
			UE_LOGF(LogSightObserver, Warning,
				"Sight detector %ls: could not close a sighting of an actor across a sense change; Verse keeps it "
				"Active until it is seen again.",
				*GetName());
		}
	}
	SightedActorEmitters.Reset();

	// Anything left had no candidate to close against; target ids are reused across proxies.
	SightedTargets.Reset();
}

verse::component* USightObserver::GetDetectorComponent() const
{
	return Detector.Get();
}

verse::entity* USightObserver::GetDetectorEntity() const
{
	verse::component* DetectorComp = Detector.Get();
	return DetectorComp ? DetectorComp->GetEntity() : nullptr;
}

void USightObserver::RequestListenerUpdate() const
{
	if (bListenerUpdatePending || !ListenerId.IsValid())
	{
		return;
	}

	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	bListenerUpdatePending = true;
	// The caller is a const observer interface method, but the listener the system updates is not const.
	USightObserver* MutableSelf = const_cast<USightObserver*>(this);
	World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(MutableSelf, [MutableSelf]()
	{
		MutableSelf->bListenerUpdatePending = false;
		// UpdateListener registers a listener it does not hold, so a detector unregistered since booking stops here.
		if (!MutableSelf->ListenerId.IsValid())
		{
			return;
		}

		if (UAIPerceptionSystem* PerceptionSystem = UAIPerceptionSystem::GetCurrent(MutableSelf->GetWorld()))
		{
			PerceptionSystem->UpdateListener(MutableSelf);
		}
	}));
}

USightObserver::EFilterVerdict USightObserver::AnySubscriberAccepts(verse::component* Emitter) const
{
	verse::sight_detector_component* SightDetector = Cast<verse::sight_detector_component>(Detector.Get());
	verse::sight_emitter_component* SightEmitter = Cast<verse::sight_emitter_component>(Emitter);
	if (!SightDetector || !SightEmitter)
	{
		return EFilterVerdict::Rejected;
	}

	FVector DetectorLocation;
	FVector DetectorDirection;
	GetLocationAndDirection(DetectorLocation, DetectorDirection);

	// A detector with no transform has no position to offer a filter. Momentary, so it is not an answer.
	if (!FAISystem::IsValidLocation(DetectorLocation))
	{
		return EFilterVerdict::Indeterminate;
	}

	const verse::FExecutionContext& Context = verse::FExecutionContext::GetActiveContext();

	// Author code runs here while the sense holds raw pointers into its query arrays.
	const USightProxyRegistry::FSenseCallScope SenseCallScope(Cast<USightProxyRegistry>(GetOuter()));

	bool bAccepts = false;
	bool bEvaluated = false;
	const AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
	{
		const TIfNoRuntimeError<bool> Accepts = SightDetector->AnySubscriberAccepts(
			Context, SightEmitter, VerseSpatialMath::FromFVector(DetectorLocation));
		bEvaluated = Accepts.IsSet();
		bAccepts = bEvaluated && Accepts.GetValue();
	});

	// A Verse runtime error leaves the transaction intact, so an unset result is checked apart from the abort.
	if (Result == AutoRTFM::ETransactionResult::AbortedByLanguage && !bLoggedFilterLanguageAbort)
	{
		bLoggedFilterLanguageAbort = true;
		UE_LOGF(LogSightObserver, Error,
			"Sight detector %ls: a subscriber filter cannot run transactionally, so its detections are never confirmed.",
			*SightDetector->GetName());
	}

	if (AutoRTFM::HasAborted(Result) || !bEvaluated)
	{
		return EFilterVerdict::Indeterminate;
	}
	return bAccepts ? EFilterVerdict::Accepted : EFilterVerdict::Rejected;
}

void USightObserver::GetLocationAndDirection(FVector& Location, FVector& Direction) const
{
	Location = FAISystem::InvalidLocation;
	Direction = FVector::ForwardVector;

	// Called against every listener every update, so a cone edited since the last digest is noticed here.
	if (SenseConfig && SenseConfig->DiffersFromDetector())
	{
		RequestListenerUpdate();
	}

	// No transform_component in the ancestry leaves InvalidLocation, which fails the cone test as out of range.
	if (const verse::entity* DetectorEntity = GetDetectorEntity())
	{
		if (const verse::transform_component* Transform = verse::transform_component::GetNearestTransformComponent(DetectorEntity))
		{
			const FTransform Global = Transform->GetGlobalFTransform();
			Location = Global.GetLocation();
			LastKnownLocation = Location;
			// The cone is aligned along the entity's Forward axis, per sight_detector_component's contract.
			Direction = Global.GetUnitAxis(EAxis::X);
		}
	}
}

FPerceptionTarget USightObserver::GetSelfAsTarget() const
{
	if (AActor* Cached = CachedBodyActor.Get())
	{
		return FPerceptionTarget::Make(Cached);
	}

	if (verse::component* DetectorComp = Detector.Get())
	{
		const UActorEntitySubsystem* ActorEntities = UActorEntitySubsystem::Get(GetWorld());
		if (AActor* BodyActor = ActorEntities ? ActorEntities->FindActorForEntity(DetectorComp->GetEntity()) : nullptr)
		{
			CachedBodyActor = BodyActor;
			return FPerceptionTarget::Make(BodyActor);
		}
	}
	return FPerceptionTarget();
}

void USightObserver::AddLineOfSightExclusions(FCollisionQueryParams& OutParams) const
{
	// Ignore the detector itself, the actor it's mounted on, and any bodies on its entity.
	if (verse::component* DetectorComp = Detector.Get())
	{
		OutParams.AddIgnoredSourceObject(DetectorComp);
		if (const AActor* BodyActor = GetSelfAsTarget().GetActor())
		{
			OutParams.AddIgnoredActor(BodyActor);
		}
		USightPerceivable::AddEntityBodyExclusions(DetectorComp->GetEntity(), OutParams);
	}
}

FPerceptionChannelAllowList USightObserver::GetPerceptionFilter() const
{
	// Exactly one channel, the sense our targets are registered with. An empty allow-list accepts nothing.
	FPerceptionChannelAllowList Filter;
	Filter.Clear();
	if (SightSenseID.IsValid())
	{
		Filter.AcceptChannel(SightSenseID);
	}
	return Filter;
}

FGenericTeamId USightObserver::GetTeamIdentifier() const
{
	// Never consulted: team is filtered in Verse and the config admits every attitude.
	return FGenericTeamId::NoTeam;
}

const IGenericTeamAgentInterface* USightObserver::GetTeamAgent() const
{
	return nullptr;
}

FPerceptionListenerID USightObserver::GetListenerId() const
{
	return ListenerId;
}

void USightObserver::StoreListenerId(const FPerceptionListenerID InListenerId)
{
	ListenerId = InListenerId;
}

const UAISenseConfig* USightObserver::GetSenseConfig(const FAISenseID& SenseID) const
{
	// Matched on the asking sense's id, which differs from the config's Implementation class for a sense subclass.
	if (!SenseConfig || SenseID != SightSenseID)
	{
		return nullptr;
	}

	// The sense digests the config as it takes it, so this is the last chance for the current cone to reach it.
	SenseConfig->SyncFromDetector();
	return SenseConfig;
}

verse::entity* USightObserver::ResolveActorTargetEntity(const FPerceptionTarget& Target) const
{
	AActor* Actor = Target.GetActor();
	const UWorld* World = GetWorld();
	if (!Actor || !World)
	{
		return nullptr;
	}

	// Lookup only: being seen by the scene graph is opt-in, and an actor is seen from the moment it has an entity.
	UActorEntitySubsystem* ActorEntities = UActorEntitySubsystem::Get(World);
	verse::entity* ActorEntity = ActorEntities ? ActorEntities->FindEntityForActor(Actor, /*bAllowCreateEntity*/ false) : nullptr;
	// The detector's own actor is excluded by actor, not just entity, since the detector may sit on a child of it.
	verse::entity* DetectorEntity = GetDetectorEntity();
	if (!ActorEntity || ActorEntity == DetectorEntity
		|| (DetectorEntity && ActorEntities->FindActorForEntity(DetectorEntity) == Actor))
	{
		return nullptr;
	}

	// Entities in different simulations cannot perceive one another, as on the authored path.
	if (DetectorEntity
		&& FObjectKey(ASimulationEntity::GetSimulationEntity(ActorEntity)) != FObjectKey(ASimulationEntity::GetSimulationEntity(DetectorEntity)))
	{
		return nullptr;
	}

	// An authored emitter speaks for its entity, enrolled or not, so a suppressed one is not reported via the actor.
	bool bHasAuthoredEmitter = false;
	FForEachEntityComponentHelper::ForEachComponent(ActorEntity, [&bHasAuthoredEmitter](verse::component* Component)
	{
		if (Cast<verse::sight_emitter_component>(Component) && !Cast<verse::actor_sight_emitter_component>(Component))
		{
			bHasAuthoredEmitter = true;
			return false;
		}
		return true;
	}, EEntityIterationFlags::IncludePending);
	return bHasAuthoredEmitter ? nullptr : ActorEntity;
}

bool USightObserver::WantsPerceptionTarget(const FPerceptionTarget& Target) const
{
	// An actor is skipped, with no line trace, until it has an entity.
	return Cast<USightPerceivable>(Target.GetPerceivable()) != nullptr || ResolveActorTargetEntity(Target) != nullptr;
}

void USightObserver::RegisterStimulus(const FPerceptionTarget& Source, const FAIStimulus& Stimulus)
{
	// The sense reports every query outcome, so the delivered set collapses "still visible" into one Active.
	const FPerceptionTargetId TargetId = Source.GetId();
	const bool bVisible = Stimulus.WasSuccessfullySensed();
	const bool bWasSighted = SightedTargets.Contains(TargetId);
	if (bVisible == bWasSighted)
	{
		// An actor's subscribers are re-asked here; the call reconciles each against its own filter, so the verdict is unused.
		if (bVisible)
		{
			if (verse::component* StandIn = SightedActorEmitters.FindRef(TargetId).Get())
			{
				AnySubscriberAccepts(StandIn);
			}
		}
		return;
	}

	// An entity's own emitter, or for a plain actor the stand-in on its interop entity.
	verse::component* EmitterComponent = nullptr;
	bool bActorTarget = false;
	if (const USightPerceivable* SightTarget = Cast<USightPerceivable>(Source.GetPerceivable()))
	{
		EmitterComponent = SightTarget->GetEmitterComponent();
	}
	else if (Source.GetActor() || !bVisible)
	{
		bActorTarget = true;
		if (!bVisible)
		{
			// The actor or its entity may already be gone, so a loss closes against the stand-in it was reported through.
			EmitterComponent = SightedActorEmitters.FindRef(TargetId).Get();
		}
		else if (verse::entity* ActorEntity = ResolveActorTargetEntity(Source))
		{
			// Get-or-create, so it costs once per actor. Transacted: it mutates composition.
			const USightProxyRegistry::FSenseCallScope SenseCallScope(Cast<USightProxyRegistry>(GetOuter()));
			const AutoRTFM::ETransactionResult CreateResult = AutoRTFM::Transact([&]
			{
				EmitterComponent = ActorEntity->GetOrCreateComponentByType<verse::actor_sight_emitter_component>();
			});
			if (AutoRTFM::HasAborted(CreateResult) || !EmitterComponent)
			{
				// Nothing recorded, so the next query retries.
				UE_LOGF(LogSightObserver, Verbose,
					"Sight detector %ls: could not create a stand-in emitter for actor %ls; not reported.",
					*GetName(), *GetNameSafe(Source.GetActor()));
				return;
			}

			// An actor no subscriber's filter accepts is not reported, as for an authored emitter; the next query asks again.
			if (AnySubscriberAccepts(EmitterComponent) != EFilterVerdict::Accepted)
			{
				return;
			}
		}
	}
	else
	{
		return;
	}

	const EDispatchResult Dispatch = DispatchToVerse(EmitterComponent, bVisible);
	if (Dispatch == EDispatchResult::Deferred && bVisible)
	{
		// The sense reports every success, so leaving the set alone gets this retried next query.
		return;
	}

	if (Dispatch != EDispatchResult::Delivered && bVisible)
	{
		// Only Unresolvable reaches here (Deferred returned above): the emitter is gone, so nothing is recorded.
		UE_LOGF(LogSightObserver, Verbose,
			"Sight detector %ls: gained sight of an emitter whose component has gone; not reported.",
			*GetName());
		return;
	}

	if (Dispatch != EDispatchResult::Delivered)
	{
		// Reported once and then cleared by the sense, so no retry arrives and the id is consumed here.
		UE_LOGF(LogSightObserver, Warning,
			"Sight detector %ls: lost-sight transition could not be delivered (%ls) and cannot be retried; "
			"Verse keeps this emitter Active until it is seen and lost again.",
			*GetName(),
			Dispatch == EDispatchResult::Deferred ? TEXT("deferred") : TEXT("emitter unresolvable"));
	}

	// Consumed. FPerceptionTargetId comes from GetUniqueID(), so a kept id can collide with a later proxy.
	if (bVisible)
	{
		SightedTargets.Add(TargetId);
		if (bActorTarget)
		{
			SightedActorEmitters.Add(TargetId, EmitterComponent);
		}
	}
	else
	{
		SightedTargets.Remove(TargetId);
		SightedActorEmitters.Remove(TargetId);
	}
}

void USightObserver::ProcessStimuli()
{
	// Nothing to drain. RegisterStimulus forwards straight into the detector's Verse dispatch queue.
}

bool USightObserver::AgeStimuli(const float ConstPerceptionAgingRate)
{
	// Nothing is stored, so nothing ages.
	return false;
}

USightObserver::EDispatchResult USightObserver::DispatchToVerse(verse::component* EmitterComponent, bool bVisible) const
{
	verse::sight_detector_component* SightDetector = Cast<verse::sight_detector_component>(Detector.Get());
	verse::sight_emitter_component* SightEmitter = Cast<verse::sight_emitter_component>(EmitterComponent);
	if (!SightDetector || !SightEmitter)
	{
		return EDispatchResult::Unresolvable;
	}

	FVector DetectorLocation;
	FVector DetectorDirection;
	GetLocationAndDirection(DetectorLocation, DetectorDirection);

	// A detector with no transform has no position to report.
	if (!FAISystem::IsValidLocation(DetectorLocation))
	{
		// A gain is reported every query, a loss only once, so only the gain can be deferred.
		if (bVisible)
		{
			return EDispatchResult::Deferred;
		}
		// The last position this detector actually resolved to.
		DetectorLocation = LastKnownLocation;
	}

	const Esense_detection_state State = bVisible
		? Esense_detection_state::Active
		: Esense_detection_state::Inactive;

	const verse::FExecutionContext& Context = verse::FExecutionContext::GetActiveContext();
	const USightProxyRegistry::FSenseCallScope SenseCallScope(Cast<USightProxyRegistry>(GetOuter()));
	const AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
	{
#if VERSEPERCEPTION_TRACE_ENABLED
		// Recorded first, in the same transaction, so the deliveries Verse makes for this change follow it.
		if (UE::VersePerception::Trace::IsRecording())
		{
			verse::entity* EmitterEntity = SightEmitter->GetEntity();
			const verse::transform_component* EmitterTransform = EmitterEntity != nullptr ? verse::transform_component::GetNearestTransformComponent(EmitterEntity) : nullptr;
			UE::VersePerception::Trace::FTransition Transition;
			Transition.Detector = SightDetector;
			Transition.Emitter = SightEmitter;
			Transition.DetectedEntity = EmitterEntity;
			Transition.Sense = UE::VersePerception::Trace::ESense::Sight;
			Transition.State = bVisible ? UE::VersePerception::Trace::EState::Active : UE::VersePerception::Trace::EState::Inactive;
			Transition.Position = EmitterTransform != nullptr ? EmitterTransform->GetGlobalFTransformUntracked().GetLocation() : FVector::ZeroVector;
			Transition.DetectorPosition = DetectorLocation;
			Transition.Value = UE::VersePerception::Trace::UnknownValue;
			UE::VersePerception::Trace::OutputTransition(Transition);
		}
#endif
		// FromFVector, not a component-wise copy. Verse vector3 is left/up/forward with the opposite winding.
		SightDetector->OnSightChange(Context, SightEmitter,
			State, VerseSpatialMath::FromFVector(DetectorLocation));
	});

	if (AutoRTFM::HasAborted(Result))
	{
		if (Result == AutoRTFM::ETransactionResult::AbortedByLanguage)
		{
			// Every retry aborts identically, so this is reported as delivered.
			UE_LOGF(LogSightObserver, Error,
				"Sight detector %ls: OnSightChange cannot run transactionally, so no sighting reaches Verse. "
				"This detector will miss detections for the rest of the session.",
				*SightDetector->GetName());
			return EDispatchResult::Delivered;
		}

		UE_LOGF(LogSightObserver, Verbose,
			"Sight detector %ls: OnSightChange aborted; transition not delivered, will retry.",
			*SightDetector->GetName());
		return EDispatchResult::Deferred;
	}
	return EDispatchResult::Delivered;
}
