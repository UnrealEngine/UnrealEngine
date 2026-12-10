// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Perception/AIPerceptionSystem.h"

#include "AISystem.h"
#include "Engine/Engine.h"
#include "EngineGlobals.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Perception/AIPerceivableInterface.h"
#include "Perception/AIPerceptionComponent.h"
#include "Perception/AIPerceptionObserverInterface.h"
#include "Perception/AISenseConfig.h"
#include "Perception/AISenseEvent.h"
#include "Perception/AISense_Hearing.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "TimerManager.h"
#include "VisualLogger/VisualLogger.h"

#if WITH_GAMEPLAY_DEBUGGER_MENU
#include "GameplayDebuggerTypes.h"
#include "GameplayDebuggerCategory.h"
#endif // WITH_GAMEPLAY_DEBUGGER_MENU

#include UE_INLINE_GENERATED_CPP_BY_NAME(AIPerceptionSystem)

DECLARE_CYCLE_STAT(TEXT("Perception System"),STAT_AI_PerceptionSys,STATGROUP_AI);
DECLARE_CYCLE_STAT(TEXT("Perception System - Process Stim"),STAT_AI_Perception_ProcessStim,STATGROUP_AI);

DEFINE_LOG_CATEGORY(LogAIPerception);

//----------------------------------------------------------------------//
// UAISenseConfig
//----------------------------------------------------------------------//
FAISenseID UAISenseConfig::GetSenseID() const
{
	TSubclassOf<UAISense> SenseClass = GetSenseImplementation();
	return UAISense::GetSenseID(SenseClass);
}

//----------------------------------------------------------------------//
// FScopedListenerContainerAccess
//----------------------------------------------------------------------//
FScopedListenerContainerAccess::FScopedListenerContainerAccess(UAIPerceptionSystem& InSystem)
	: System(InSystem)
	, Container(InSystem.ListenerContainer)
{
	// Listener iteration is game-thread only; the container and depth counter are not thread-safe.
	ensureMsgf(IsInGameThread(), TEXT("FScopedListenerContainerAccess must be created on the game thread; listener iteration is not thread-safe"));
	++System.ListenerIterationDepth;
}

FScopedListenerContainerAccess::~FScopedListenerContainerAccess()
{
	checkSlow(System.ListenerIterationDepth > 0);
	--System.ListenerIterationDepth;

	// Deliberately no flush here: a scope can close inside an async-trace delegate (e.g.
	// UAISense_Sight::OnPendingQueryProcessed) while the non-recursive QueriesListAccessDetector is held, and
	// flushing would re-enter it through the listener-removal notifications. Deferred changes drain at a
	// single point in Tick instead, so an out-of-Tick change lands no later than the next Tick.
}

FScopedListenerContainerAccess UAIPerceptionSystem::GetListenersScoped()
{
	return FScopedListenerContainerAccess(*this);
}

AIPerception::FListenerMap& UAIPerceptionSystem::GetListenersMap()
{
	return ListenerContainer;
}

//----------------------------------------------------------------------//
// UAIPerceptionSystem
//----------------------------------------------------------------------//
UAIPerceptionSystem::UAIPerceptionSystem(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
	, PerceptionAgingRate(0.3f)
	, bHandlePawnNotification(false)
	, NextStimuliAgingTick(0.)
	, CurrentTime(0.)
	, ListenerIterationDepth(0)
{
	StimuliSourceEndPlayDelegate.BindDynamic(this, &UAIPerceptionSystem::OnPerceptionStimuliSourceEndPlay);
}

UAISense* UAIPerceptionSystem::FindInstantiatedSenseOfClass(TSubclassOf<UAISense> SenseClass) const
{
	if (!SenseClass)
	{
		return nullptr;
	}

	UAISense* Best = nullptr;
	for (const TObjectPtr<UAISense>& Sense : Senses)
	{
		if (Sense && Sense->IsA(SenseClass)
			&& (Best == nullptr || Sense->GetClass()->IsChildOf(Best->GetClass())))
		{
			Best = Sense;
		}
	}
	return Best;
}

FAISenseID UAIPerceptionSystem::RegisterSenseClass(TSubclassOf<UAISense> SenseClass)
{
	check(SenseClass);
	FAISenseID SenseID = UAISense::GetSenseID(SenseClass);
	if (SenseID.IsValid() == false)
	{
		UAISense* SenseCDO = GetMutableDefault<UAISense>(SenseClass);
		SenseID = SenseCDO->UpdateSenseID();

		if (SenseID.IsValid() == false)
		{
			// @todo log a message here
			return FAISenseID::InvalidID();
		}
	}

	if (SenseID.Index >= Senses.Num())
	{
		const int32 ItemsToAdd = SenseID.Index - Senses.Num() + 1;
		Senses.AddZeroed(ItemsToAdd);
	}

	if (Senses[SenseID] == nullptr)
	{
		Senses[SenseID] = NewObject<UAISense>(this, SenseClass);
		check(Senses[SenseID]);
		bHandlePawnNotification |= Senses[SenseID]->ShouldAutoRegisterAllPawnsAsSources() || Senses[SenseID]->WantsNewPawnNotification();

		if (Senses[SenseID]->ShouldAutoRegisterAllPawnsAsSources())
		{
			UWorld* World = GetWorld();
			if (World->HasBegunPlay())
			{
				// this @hack is required due to UAIPerceptionSystem::RegisterSenseClass
				// being potentially called from UAIPerceptionComponent::OnRegister
				// and at that point UWorld might not have registered 
				// the pawn related to given UAIPerceptionComponent.
				World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateUObject(this, &UAIPerceptionSystem::RegisterAllPawnsAsSourcesForSense, SenseID));
			}
			// otherwise it will get called in StartPlay()
		}

		// make senses v-log to perception system's log
		REDIRECT_OBJECT_TO_VLOG(Senses[SenseID], this);
		UE_VLOG(this, LogAIPerception, Log, TEXT("Registering sense %s"), *Senses[SenseID]->GetName());

		// Last, so a subscriber that calls back into this system sees a fully set up sense.
		OnSenseInstantiated.Broadcast(*Senses[SenseID]);
	}

	return SenseID;
}

TStatId UAIPerceptionSystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UAIPerceptionSystem, STATGROUP_Tickables);
}

void UAIPerceptionSystem::RegisterSource(FAISenseID SenseID, AActor& SourceActor)
{
	ensure(IsSenseInstantiated(SenseID));
	SourcesToRegister.AddUnique(FPerceptionSourceRegistration(SenseID, &SourceActor));
}

void UAIPerceptionSystem::PerformSourceRegistration()
{
	SCOPE_CYCLE_COUNTER(STAT_AI_PerceptionSys);

	for (const FPerceptionSourceRegistration& PercSource : SourcesToRegister)
	{
		AActor* SourceActor = PercSource.Source.Get();
		if (SourceActor != nullptr && SourceActor->IsPendingKillPending() == false && Senses[PercSource.SenseID] != nullptr)
		{
			Senses[PercSource.SenseID]->RegisterSource(*SourceActor);

			// hook into notification about actor's EndPlay to remove it as a source 
			SourceActor->OnEndPlay.AddUnique(StimuliSourceEndPlayDelegate);

			// store information we have this actor as given sense's source
			FPerceptionStimuliSource& StimuliSource = RegisteredStimuliSources.FindOrAdd(SourceActor);
			StimuliSource.SourceActor = SourceActor;
			StimuliSource.RelevantSenses.AcceptChannel(PercSource.SenseID);
		}
	}

	SourcesToRegister.Reset();
}

void UAIPerceptionSystem::OnNewListener(const FPerceptionListener& NewListener)
{
	for (UAISense* const SenseInstance : Senses)
	{
		// @todo filter out the ones that do not declare using this sense
		if (SenseInstance != nullptr && NewListener.HasSense(SenseInstance->GetSenseID()))
		{
			SenseInstance->OnNewListener(NewListener);
		}
	}
}

void UAIPerceptionSystem::OnListenerUpdate(const FPerceptionListener& UpdatedListener)
{
	for (UAISense* const SenseInstance : Senses)
	{
		if (SenseInstance != nullptr)
		{
			SenseInstance->OnListenerUpdate(UpdatedListener);
		}
	}
}

void UAIPerceptionSystem::Tick(float DeltaSeconds)
{
	SCOPE_CYCLE_COUNTER(STAT_AI_PerceptionSys);
	SCOPE_CYCLE_COUNTER(STAT_AI_Overall);
	CSV_SCOPED_TIMING_STAT_EXCLUSIVE(AIPerception);


	// if no new stimuli
	// and it's not time to remove stimuli from "know events"

	UWorld* World = GEngine->GetWorldFromContextObjectChecked(GetOuter());
	check(World);

	if (World->bPlayersOnly == false)
	{
		// cache it
		CurrentTime = World->GetTimeSeconds();
		
		if (SourcesToRegister.Num() > 0)
		{
			PerformSourceRegistration();
		}

		bool bSomeListenersNeedUpdateDueToStimuliAging = false;
		if (NextStimuliAgingTick <= CurrentTime)
		{
			constexpr double Precision = 1./64.;
			const float AgingDt = FloatCastChecked<float>(CurrentTime - NextStimuliAgingTick, Precision);
			bSomeListenersNeedUpdateDueToStimuliAging = AgeStimuli(PerceptionAgingRate + AgingDt);
			NextStimuliAgingTick = CurrentTime + PerceptionAgingRate;
		}

		bool bNeedsUpdate = false;
		for (UAISense* const SenseInstance : Senses)
		{
			bNeedsUpdate |= SenseInstance != nullptr && SenseInstance->ProgressTime(DeltaSeconds);
		}
		
		FScopedListenerContainerAccess ListenerAccess(*this);
		AIPerception::FListenerMap& Listeners = ListenerAccess.Get();

		if (bNeedsUpdate)
		{
			// first update cached location of all listener, and remove invalid listeners
			for (AIPerception::FListenerMap::TIterator ListenerIt(Listeners); ListenerIt; ++ListenerIt)
			{
				if (!ListenerIt->Value.Listener.IsValid())
				{
					OnListenerRemoved(ListenerIt->Value);
					ListenerIt.RemoveCurrent();
				}
				else if (!ListenerIt->Value.IsPendingRemoval())
				{
					ListenerIt->Value.CacheLocation();
				}
				// else: deferred-unregistered this tick; leave it for the flush, don't cache.
			}

			for (UAISense* const SenseInstance : Senses)
			{
				if (SenseInstance != nullptr)
				{
					SenseInstance->Tick();
				}
			}
		}
		{
			SCOPE_CYCLE_COUNTER(STAT_AI_Perception_ProcessStim);
			/** no point in sorting if no new stimuli was processed */
			const bool bStimuliDelivered = DeliverDelayedStimuli(bNeedsUpdate ? RequiresSorting : NoNeedToSort);

			if (bNeedsUpdate || bStimuliDelivered || bSomeListenersNeedUpdateDueToStimuliAging)
			{
				for (AIPerception::FListenerMap::TIterator ListenerIt(Listeners); ListenerIt; ++ListenerIt)
				{
					// Skip entries that are gone (owner destroyed) or deferred-unregistered this tick; both
					// linger in the map until the flush.
					if (!ListenerIt->Value.Listener.IsValid() || ListenerIt->Value.IsPendingRemoval())
					{
						continue;
					}

					if (ListenerIt->Value.HasAnyNewStimuli())
					{
						ListenerIt->Value.ProcessStimuli();
					}
				}
			}
		}
	}

	// Single deliberate drain point for add/removes deferred while a scope was open - this Tick's own
	// iteration, or an out-of-Tick scope since the last Tick. Runs at depth 0, so listener notifications
	// never fire on an arbitrary caller's stack; the scope destructor never flushes (see it).
	FlushPendingListenerChanges();
}

bool UAIPerceptionSystem::AgeStimuli(const float Amount)
{
	ensure(Amount >= 0.f);
	bool bTagged = false;
	
	FScopedListenerContainerAccess ListenerAccess(*this);
	AIPerception::FListenerMap& Listeners = ListenerAccess.Get();

	for (AIPerception::FListenerMap::TIterator ListenerIt(Listeners); ListenerIt; ++ListenerIt)
	{
		FPerceptionListener& Listener = ListenerIt->Value;
		if (Listener.Listener.IsValid() && !Listener.IsPendingRemoval())
		{
			// AgeStimuli will return true if this listener requires an update after stimuli aging
			if (Listener.Listener->AgeStimuli(Amount))
			{
				Listener.MarkForStimulusProcessing();
				bTagged = true;
			}
		}
	}
	return bTagged;
}

UAIPerceptionSystem* UAIPerceptionSystem::GetCurrent(UObject* WorldContextObject)
{
	UWorld* World = Cast<UWorld>(WorldContextObject);
	if (World == nullptr && WorldContextObject != nullptr)
	{
		World = GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::LogAndReturnNull);
	}

	if (World && World->GetAISystem())
	{
		UAISystem* AISys = CastChecked<UAISystem>(World->GetAISystem());

		return AISys->GetPerceptionSystem();
	}

	return nullptr;
}

UAIPerceptionSystem* UAIPerceptionSystem::GetCurrent(UWorld& World)
{
	if (World.GetAISystem())
	{
		check(Cast<UAISystem>(World.GetAISystem()));
		UAISystem* AISys = (UAISystem*)(World.GetAISystem());

		return AISys->GetPerceptionSystem();
	}

	return nullptr;
}

void UAIPerceptionSystem::UpdateListener(UAIPerceptionComponent& Listener)
{
	// Forward to the interface implementation - the component is an IAIPerceptionObserverInterface.
	UpdateListener(static_cast<IAIPerceptionObserverInterface*>(&Listener));
}

void UAIPerceptionSystem::UpdateListener(TNotNull<IAIPerceptionObserverInterface*> Listener)
{
	SCOPE_CYCLE_COUNTER(STAT_AI_PerceptionSys);

	if (!IsValid(Cast<UObject>(NotNullGet(Listener))))
	{
		UnregisterListener(Listener);
		return;
	}

	const FPerceptionListenerID ListenerId = Listener->GetListenerId();

	if (ListenerId != FPerceptionListenerID::InvalidID())
	{
		// Find, not operator[]: a listener awaiting deferred registration has an id but isn't in the map yet,
		// and operator[] would insert a bogus entry. Its state is captured at flush, so a miss is a no-op.
		// Never returns a pending-removal entry: UnregisterListener flags the entry and clears the component's
		// own id before returning, so a flagged component next arrives with an invalid id and takes the else
		// branch. A guard here can't fire.
		if (FPerceptionListener* ListenerEntry = ListenerContainer.Find(ListenerId))
		{
			ListenerEntry->UpdateListenerProperties(Listener);
			OnListenerUpdate(*ListenerEntry);
		}
	}
	else
	{
		const FPerceptionListenerID NewListenerId = FPerceptionListenerID::GetNextID();
		Listener->StoreListenerId(NewListenerId);

		if (IsIteratingListeners())
		{
			// Defer: adding now could rehash the map under the active iterator.
			ListenersPendingRegistration.AddUnique(NotNullGet(Listener));
		}
		else
		{
			AddListenerToContainer(NewListenerId, Listener);
		}
	}
}

void UAIPerceptionSystem::OnListenerConfigUpdated(FAISenseID SenseID, const UAIPerceptionComponent& Listener)
{
	SCOPE_CYCLE_COUNTER(STAT_AI_PerceptionSys);

	if (!IsSenseInstantiated(SenseID))
	{
		UE_LOGF(LogAIPerception, Warning, "Sense must exist to update its sense config");
		return;
	}

	const FPerceptionListenerID ListenerId = Listener.GetListenerId();
	if (ListenerId == FPerceptionListenerID::InvalidID() || !ListenerContainer.Contains(ListenerId))
	{
		UE_LOGF(LogAIPerception, Warning, "Listener must have a valid id to update its sense config");
		return;
	}

	FPerceptionListener& ListenerEntry = ListenerContainer[ListenerId];
	check(ListenerEntry.Listener.IsValid() && ListenerEntry.Listener.GetObject() == &Listener);

	Senses[SenseID]->OnListenerConfigUpdated(ListenerEntry);
}

void UAIPerceptionSystem::UnregisterListener(UAIPerceptionComponent& Listener)
{
	// Forward to the interface implementation - the component is an IAIPerceptionObserverInterface.
	UnregisterListener(static_cast<IAIPerceptionObserverInterface*>(&Listener));
}

void UAIPerceptionSystem::UnregisterListener(TNotNull<IAIPerceptionObserverInterface*> Listener)
{
	SCOPE_CYCLE_COUNTER(STAT_AI_PerceptionSys);

	const FPerceptionListenerID ListenerId = Listener->GetListenerId();

	if (ListenerId == FPerceptionListenerID::InvalidID())
	{
		return;
	}

	if (IsIteratingListeners())
	{
		// Defer: removing now would corrupt the active iterator. Flag the entry so the processing loops
		// skip it right away - its weak ptr stays valid until the owner is destroyed, so IsValid() alone
		// wouldn't catch a same-tick deferred unregister.
		if (FPerceptionListener* ListenerEntry = ListenerContainer.Find(ListenerId))
		{
			ListenersPendingRemoval.AddUnique(ListenerId);
			ListenerEntry->MarkPendingRemoval();
		}

		// Cancel any deferred registration for this component.
		ListenersPendingRegistration.RemoveAll([&Listener](const TWeakInterfacePtr<IAIPerceptionObserverInterface>& Pending)
		{
			return Pending.Get() == NotNullGet(Listener);
		});

		// Mark it unregistered now so a not-yet-inserted (deferred) listener stops being iterated.
		Listener->StoreListenerId(FPerceptionListenerID::InvalidID());
		return;
	}

	// Drop any not-yet-flushed registration for this component; it may only be pending (valid id, not in
	// the map yet) if it was deferred-registered from a scope outside Tick.
	ListenersPendingRegistration.RemoveAll([&Listener](const TWeakInterfacePtr<IAIPerceptionObserverInterface>& Pending)
	{
		return Pending.Get() == NotNullGet(Listener);
	});

	// The entry may already be gone (removed by the invalid-listener cleanup loop, or never inserted); the
	// identity assertion and the found/removed result come from RemoveListenerFromContainer.
	RemoveListenerFromContainer(ListenerId, NotNullGet(Listener));
	Listener->StoreListenerId(FPerceptionListenerID::InvalidID());
}

void UAIPerceptionSystem::SnapshotListeners(TArray<FPerceptionListenerSnapshot>& OutSnapshot) const
{
	// Produced on the game thread so it doesn't race live mutation; the snapshot is UObject-free and
	// safe to read from any thread afterwards.
	ensureMsgf(IsInGameThread(), TEXT("SnapshotListeners must be called on the game thread"));

	OutSnapshot.Reset();
	OutSnapshot.Reserve(ListenerContainer.Num());
	for (const TPair<FPerceptionListenerID, FPerceptionListener>& Pair : ListenerContainer)
	{
		const FPerceptionListener& Listener = Pair.Value;

		// Match the live processing loops: skip destroyed owners and listeners deferred-unregistered this tick.
		if (!Listener.Listener.IsValid() || Listener.IsPendingRemoval())
		{
			continue;
		}

		FPerceptionListenerSnapshot& Snapshot = OutSnapshot.AddDefaulted_GetRef();
		Snapshot.ListenerID = Listener.GetListenerID();
		Snapshot.CachedLocation = Listener.CachedLocation;
		Snapshot.CachedDirection = Listener.CachedDirection;
		Snapshot.TeamIdentifier = Listener.TeamIdentifier;
		Snapshot.Filter = Listener.Filter;
	}
}

void UAIPerceptionSystem::AddListenerToContainer(const FPerceptionListenerID ListenerId, TNotNull<IAIPerceptionObserverInterface*> Listener)
{
	// Raw mutation must never happen mid-iteration - callers defer while iterating.
	ensureMsgf(!IsIteratingListeners(), TEXT("AddListenerToContainer called during listener iteration; registration must defer"));
	// ListenerId is a freshly generated id; the caller guarantees it isn't already present.
	checkSlow(!ListenerContainer.Contains(ListenerId));

	FPerceptionListener& ListenerEntry = ListenerContainer.Add(ListenerId, FPerceptionListener(Listener));
	ListenerEntry.CacheLocation();
	OnNewListener(ListenerContainer[ListenerId]);
}

bool UAIPerceptionSystem::RemoveListenerFromContainer(const FPerceptionListenerID ListenerId, const IAIPerceptionObserverInterface* ExpectedListener)
{
	// Raw mutation must never happen mid-iteration - callers defer while iterating.
	ensureMsgf(!IsIteratingListeners(), TEXT("RemoveListenerFromContainer called during listener iteration; removal must defer"));

	// May already be gone (e.g. RemoveCurrent'd by the invalid-listener cleanup loop) - then it's a no-op.
	if (FPerceptionListener* ListenerEntry = ListenerContainer.Find(ListenerId))
	{
		check(ExpectedListener == nullptr
			|| ListenerEntry->Listener.IsValid() == false
			|| ListenerEntry->Listener.Get() == ExpectedListener);

		OnListenerRemoved(*ListenerEntry);
		ListenerContainer.Remove(ListenerId);
		return true;
	}
	return false;
}

void UAIPerceptionSystem::FlushPendingListenerChanges()
{
	ensureMsgf(!IsIteratingListeners(), TEXT("FlushPendingListenerChanges must run after listener iteration has finished"));

	// The add/remove notifications below can open their own scoped access and enqueue further changes.
	// Guard against re-entry (the loop below drains those) and never let those enqueues realloc the arrays
	// we're iterating - drain into locals instead.
	if (bFlushingListenerChanges)
	{
		return;
	}
	TGuardValue<bool> FlushGuard(bFlushingListenerChanges, true);

	while (ListenersPendingRemoval.Num() > 0 || ListenersPendingRegistration.Num() > 0)
	{
		const TArray<FPerceptionListenerID> RemovalsToProcess = MoveTemp(ListenersPendingRemoval);
		ListenersPendingRemoval.Reset();

		const TArray<TWeakInterfacePtr<IAIPerceptionObserverInterface>> RegistrationsToProcess = MoveTemp(ListenersPendingRegistration);
		ListenersPendingRegistration.Reset();

		for (const FPerceptionListenerID& ListenerId : RemovalsToProcess)
		{
			RemoveListenerFromContainer(ListenerId);
		}

		for (const TWeakInterfacePtr<IAIPerceptionObserverInterface>& WeakListener : RegistrationsToProcess)
		{
			IAIPerceptionObserverInterface* ListenerComp = WeakListener.Get();
			if (ListenerComp == nullptr)
			{
				continue;
			}

			// InvalidID => unregistered before the flush; already present => nothing to do.
			const FPerceptionListenerID ListenerId = ListenerComp->GetListenerId();
			if (ListenerId == FPerceptionListenerID::InvalidID() || ListenerContainer.Contains(ListenerId))
			{
				continue;
			}

			AddListenerToContainer(ListenerId, ListenerComp);
		}
	}
}

void UAIPerceptionSystem::UnregisterSource(AActor& SourceActor, const TSubclassOf<UAISense> Sense)
{
	// Log a message if it turns out the source actor was not registered nor pending registration
	bool bSourceWasKnown = false;
	
	FPerceptionStimuliSource* StimuliSource = RegisteredStimuliSources.Find(&SourceActor);
	if (StimuliSource)
	{
		// Source actor was registered
		bSourceWasKnown = true;

		// A single sense can be targeted, or Sense == null for all senses
		if (Sense)
		{
			// Unregister the source actor from a single sense
			const FAISenseID SenseID = UAISense::GetSenseID(Sense);
			if (IsSenseInstantiated(SenseID) && StimuliSource->RelevantSenses.ShouldRespondToChannel(Senses[SenseID]->GetSenseID()))
			{
				Senses[SenseID]->UnregisterSource(SourceActor);
				StimuliSource->RelevantSenses.FilterOutChannel(SenseID);
			}
		}
		else
		{
			// Unregister the source actor from all senses
			for (UAISense* const SenseInstance : Senses)
			{
				if (SenseInstance != nullptr && StimuliSource->RelevantSenses.ShouldRespondToChannel(SenseInstance->GetSenseID()))
				{
					SenseInstance->UnregisterSource(SourceActor);
				}
			}
			StimuliSource->RelevantSenses.Clear();
		}

		// If the source actor is no longer relevant for any senses, we can remove its stimuli source entry
		if (StimuliSource->RelevantSenses.IsEmpty())
		{
			SourceActor.OnEndPlay.Remove(StimuliSourceEndPlayDelegate);
			RegisteredStimuliSources.Remove(&SourceActor);
		}
	}
	
	// Remove this from any pending adds (add/remove same frame)
	for (int32 RemoveIndex = SourcesToRegister.Num() - 1; RemoveIndex >= 0; RemoveIndex--)
	{
		if (SourcesToRegister[RemoveIndex].Source == &SourceActor)
		{
			// Source actor was pending registration
			bSourceWasKnown = true;

			// A single sense can be targeted, or Sense == null for all senses
			if (!Sense || SourcesToRegister[RemoveIndex].SenseID == UAISense::GetSenseID(Sense))
			{
				SourcesToRegister.RemoveAt(RemoveIndex, EAllowShrinking::No);
			}
		}
	}

	// Log if SourceActor was not registered or pending registration for any sense
	if (!bSourceWasKnown)
	{
		UE_VLOG(this, LogAIPerception, Log, TEXT("UnregisterSource called for %s but it doesn't seem to be registered as a source"), *SourceActor.GetName());
	}
}

void UAIPerceptionSystem::OnListenerRemoved(const FPerceptionListener& NewListener)
{
	for (UAISense* const SenseInstance : Senses)
	{
		if (SenseInstance != nullptr && NewListener.HasSense(SenseInstance->GetSenseID()))
		{
			SenseInstance->OnListenerRemoved(NewListener);
		}
	}
}

void UAIPerceptionSystem::OnListenerForgetsActor(const UAIPerceptionComponent& Listener, AActor& ActorToForget)
{
	const FPerceptionListenerID ListenerId = Listener.GetListenerId();
	
	if (ListenerId != FPerceptionListenerID::InvalidID())
	{
		if (FPerceptionListener* ListenerEntry = ListenerContainer.Find(ListenerId))
		{
			for (UAISense* Sense : Senses)
			{
				if (Sense != nullptr && Sense->NeedsNotificationOnForgetting() && ListenerEntry->HasSense(Sense->GetSenseID()))
				{
					Sense->OnListenerForgetsActor(*ListenerEntry, ActorToForget);
				}
			}
		}
	}
}

void UAIPerceptionSystem::OnListenerForgetsTarget(TNotNull<const UAIPerceptionComponent*> Listener, FPerceptionTargetId TargetId)
{
	const FPerceptionListenerID ListenerId = Listener->GetListenerId();

	if (ListenerId != FPerceptionListenerID::InvalidID())
	{
		if (FPerceptionListener* ListenerEntry = ListenerContainer.Find(ListenerId))
		{
			for (UAISense* Sense : Senses)
			{
				if (Sense != nullptr && Sense->NeedsNotificationOnForgetting() && ListenerEntry->HasSense(Sense->GetSenseID()))
				{
					Sense->OnListenerForgetsTarget(*ListenerEntry, TargetId);
				}
			}
		}
	}
}

void UAIPerceptionSystem::OnListenerForgetsAll(const UAIPerceptionComponent& Listener)
{
	const FPerceptionListenerID ListenerId = Listener.GetListenerId();
	
	if (ListenerId != FPerceptionListenerID::InvalidID())
	{
		if (FPerceptionListener* ListenerEntry = ListenerContainer.Find(ListenerId))
		{
			for (UAISense* Sense : Senses)
			{
				if (Sense != nullptr && Sense->NeedsNotificationOnForgetting() && ListenerEntry->HasSense(Sense->GetSenseID()))
				{
					Sense->OnListenerForgetsAll(*ListenerEntry);
				}
			}
		}
	}
}

void UAIPerceptionSystem::RegisterDelayedStimulus(FPerceptionListenerID ListenerId, float Delay, AActor* Instigator, const FAIStimulus& Stimulus)
{
	FDelayedStimulus DelayedStimulus;
	DelayedStimulus.DeliveryTimestamp = CurrentTime + Delay;
	DelayedStimulus.ListenerId = ListenerId;
	DelayedStimulus.Instigator = Instigator;
	DelayedStimulus.Stimulus = Stimulus;
	DelayedStimuli.Add(DelayedStimulus);
}

bool UAIPerceptionSystem::DeliverDelayedStimuli(UAIPerceptionSystem::EDelayedStimulusSorting Sorting)
{
	struct FTimestampSort
	{ 
		bool operator()(const FDelayedStimulus& A, const FDelayedStimulus& B) const
		{
			return A.DeliveryTimestamp < B.DeliveryTimestamp;
		}
	};

	if (DelayedStimuli.Num() <= 0)
	{
		return false;
	}

	if (Sorting == RequiresSorting)
	{
		DelayedStimuli.Sort(FTimestampSort());
	}

	int Index = 0;
	while (Index < DelayedStimuli.Num() && DelayedStimuli[Index].DeliveryTimestamp < CurrentTime)
	{
		FDelayedStimulus& DelayedStimulus = DelayedStimuli[Index];
		
		if (DelayedStimulus.ListenerId != FPerceptionListenerID::InvalidID())
		{
			if (FPerceptionListener* ListenerEntry = ListenerContainer.Find(DelayedStimulus.ListenerId))
			{
				// Skip a destroyed owner, or a listener that deferred-unregistered this tick (still in the
				// map, weak ptr still valid, flagged for removal).
				// Gate independent of FPerceptionListener::RegisterStimulus: the delayed path
				// (RegisterDelayedStimulus, used by the Hearing senses) stores a raw ListenerId with no flag
				// check, so this is what keeps a flagged listener out of it. Keep it.
				if (ListenerEntry->Listener.IsValid() && !ListenerEntry->IsPendingRemoval())
				{
					// deliver
					ListenerEntry->RegisterStimulus(DelayedStimulus.Instigator.Get(), DelayedStimulus.Stimulus);
				}
			}
		}

		++Index;
	}

	DelayedStimuli.RemoveAt(0, Index, EAllowShrinking::No);

	return Index > 0;
}

void UAIPerceptionSystem::MakeNoiseImpl(AActor* NoiseMaker, float Loudness, APawn* NoiseInstigator, const FVector& NoiseLocation, float MaxRange, FName Tag)
{
	UE_CLOGF(NoiseMaker == nullptr && NoiseInstigator == nullptr, LogAIPerception, Warning
		, "UAIPerceptionSystem::MakeNoiseImpl called with both NoiseMaker and NoiseInstigator being null. Unable to resolve UWorld context!");
	
	UWorld* World = NoiseMaker ? NoiseMaker->GetWorld() : (NoiseInstigator ? NoiseInstigator->GetWorld() : nullptr);

	if (World)
	{
		UAIPerceptionSystem::OnEvent(World, FAINoiseEvent(NoiseInstigator ? NoiseInstigator : NoiseMaker
			, NoiseLocation
			, Loudness
			, MaxRange
			, Tag));
	}
}

void UAIPerceptionSystem::OnNewPawn(APawn& Pawn)
{
	if (bHandlePawnNotification == false)
	{
		return;
	}

	for (UAISense* Sense : Senses)
	{
		if (Sense == nullptr)
		{
			continue;
		}

		if (Sense->WantsNewPawnNotification())
		{
			Sense->OnNewPawn(Pawn);
		}

		if (Sense->ShouldAutoRegisterAllPawnsAsSources())
		{
			FAISenseID SenseID = Sense->GetSenseID();
			check(IsSenseInstantiated(SenseID));
			RegisterSource(SenseID, Pawn);
		}
	}
}

void UAIPerceptionSystem::RegisterSource(AActor& SourceActor)
{
	for (UAISense* Sense : Senses)
	{
		if (Sense == nullptr)
		{
			continue;
		}

		const FAISenseID SenseID = Sense->GetSenseID();
		if (IsSenseInstantiated(SenseID))
		{
			RegisterSource(SenseID, SourceActor);
		}
	}
}

void UAIPerceptionSystem::StartPlay()
{
	for (UAISense* Sense : Senses)
	{
		if (Sense != nullptr && Sense->ShouldAutoRegisterAllPawnsAsSources())
		{
			FAISenseID SenseID = Sense->GetSenseID();
			RegisterAllPawnsAsSourcesForSense(SenseID);
		}
	}

	UWorld* World = GetWorld();
	NextStimuliAgingTick = World ? World->GetTimeSeconds() : 0.;
}

void UAIPerceptionSystem::RegisterAllPawnsAsSourcesForSense(FAISenseID SenseID)
{
	UWorld* World = GetWorld();
	for (TActorIterator<APawn> PawnIt(World); PawnIt; ++PawnIt)
	{
		RegisterSource(SenseID, **PawnIt);
	}
}

bool UAIPerceptionSystem::RegisterPerceptionStimuliSource(UObject* WorldContextObject, TSubclassOf<UAISense> Sense, AActor* Target)
{
	bool bResult = false;
	if (Sense && Target)
	{
		UWorld* World = GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::LogAndReturnNull);
		if (World && World->GetAISystem())
		{
			UAISystem* AISys = Cast<UAISystem>(World->GetAISystem());
			if (AISys != nullptr && AISys->GetPerceptionSystem() != nullptr)
			{
				// just a cache
				UAIPerceptionSystem* PerceptionSys = AISys->GetPerceptionSystem();
				
				PerceptionSys->RegisterSourceForSenseClass(Sense, *Target);

				bResult = true;
			}
		}
	}

	return bResult;
}

void UAIPerceptionSystem::RegisterSourceForSenseClass(TSubclassOf<UAISense> Sense, AActor& Target)	
{
	FAISenseID SenseID = UAISense::GetSenseID(Sense);
	if (IsSenseInstantiated(SenseID) == false)
	{
		SenseID = RegisterSenseClass(Sense);
	}

	RegisterSource(SenseID, Target);
}

void UAIPerceptionSystem::OnPerceptionStimuliSourceEndPlay(AActor* Actor, EEndPlayReason::Type EndPlayReason)
{
	UnregisterSource(*Actor);
}

void UAIPerceptionSystem::OnWorldCleanup()
{
	// Remove the perception system's bindings from live actors, so that a save does not write them.
	
	// Moved out first so a re-entrant UnregisterSource during the loop finds nothing to do.
	TMap<const AActor*, FPerceptionStimuliSource> Sources = MoveTemp(RegisteredStimuliSources);
	RegisteredStimuliSources.Reset();
	SourcesToRegister.Reset();

	for (const TPair<const AActor*, FPerceptionStimuliSource>& Source : Sources)
	{
		// The map key can point at a destroyed actor; only the weak pointer is safe to resolve.
		if (AActor* SourceActor = Source.Value.SourceActor.Get())
		{
			SourceActor->OnEndPlay.Remove(StimuliSourceEndPlayDelegate);
		}
	}
}

TSubclassOf<UAISense> UAIPerceptionSystem::GetSenseClassForStimulus(UObject* WorldContextObject, const FAIStimulus& Stimulus)
{
	TSubclassOf<UAISense> Result = nullptr;
	UAIPerceptionSystem* PercSys = GetCurrent(WorldContextObject);
	if (PercSys && PercSys->Senses.IsValidIndex(Stimulus.Type) && PercSys->Senses[Stimulus.Type] != nullptr)
	{
		Result = PercSys->Senses[Stimulus.Type]->GetClass();
	}

	return Result;
}

//----------------------------------------------------------------------//
// Blueprint API
//----------------------------------------------------------------------//
void UAIPerceptionSystem::ReportEvent(UAISenseEvent* PerceptionEvent)
{
	if (PerceptionEvent)
	{
		FString ReportError;
		if (!PerceptionEvent->CanBeReported(ReportError))
		{
			UE_VLOG_UELOGF(this, LogAIPerception, Warning, "%hs: dropping %ls: %ls", __FUNCTION__, *PerceptionEvent->GetName(), *ReportError);
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("ReportEvent: %s"), *ReportError));
			return;
		}

		const FAISenseID SenseID = PerceptionEvent->GetSenseID();
		if (SenseID.IsValid() && Senses.IsValidIndex(SenseID) && Senses[SenseID] != nullptr)
		{
			Senses[SenseID]->RegisterWrappedEvent(*PerceptionEvent);
		}
		else
		{
			UE_VLOG(this, LogAIPerception, Log, TEXT("Skipping perception event %s since related sense class has not been registered (no listeners)")
				, *PerceptionEvent->GetName());
			PerceptionEvent->DrawToVLog(*this);
		}
	}
}

void UAIPerceptionSystem::ReportPerceptionEvent(UObject* WorldContextObject, UAISenseEvent* PerceptionEvent)
{
	UAIPerceptionSystem* PerceptionSys = GetCurrent(WorldContextObject);
	if (PerceptionSys != nullptr)
	{
		PerceptionSys->ReportEvent(PerceptionEvent);
	}
}

//----------------------------------------------------------------------//
// Debug
//----------------------------------------------------------------------//
#if WITH_GAMEPLAY_DEBUGGER_MENU
void UAIPerceptionSystem::DescribeSelfToGameplayDebugger(FGameplayDebuggerCategory& DebuggerCategory) const
{
	DebuggerCategory.AddTextLine(FString::Printf(TEXT("%d Listeners"), ListenerContainer.Num()));

	for (const UAISense* Sense : Senses)
	{
		if (Sense)
		{
			Sense->DescribeSelfToGameplayDebugger(*this, DebuggerCategory);
		}
	}
}
#endif // WITH_GAMEPLAY_DEBUGGER_MENU