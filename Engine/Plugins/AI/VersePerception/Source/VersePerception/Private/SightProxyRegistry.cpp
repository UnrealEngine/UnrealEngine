// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SightProxyRegistry.h"

#include "Component.h"
#include "Engine/World.h"
#include "TimerManager.h"
#include "Entity.h"
#include "Perception/AIPerceptionSystem.h"
#include "Perception/AISense_Sight.h"
#include "SightObserver.h"
#include "SightPerceivable.h"

DEFINE_LOG_CATEGORY_STATIC(LogSightRegistry, Log, All);

namespace
{
	/** Registrations between sweeps; the sweep is linear. */
	constexpr int32 PruneInterval = 32;

	/** How often the sweep runs regardless of registration traffic, in seconds. */
	constexpr float PruneIntervalSeconds = 5.f;
}


UAISense_Sight* USightProxyRegistry::ResolveSightSense()
{
	if (UAISense_Sight* Cached = CachedSightSense.Get())
	{
		return Cached;
	}

	UAIPerceptionSystem* PerceptionSystem = UAIPerceptionSystem::GetCurrent(GetWorld());
	if (!PerceptionSystem)
	{
		return nullptr;
	}

	// Subscribed before either path returns; OnSenseInstantiated ignores a broadcast made before the first sense resolves.
	if (!SenseInstantiatedHandle.IsValid())
	{
		SenseInstantiatedHandle = PerceptionSystem->OnSenseInstantiated.AddUObject(
			this, &USightProxyRegistry::OnSenseInstantiated);
		SubscribedPerceptionSystem = PerceptionSystem;
	}

	// Adopt an existing sight sense, e.g. a game's subclass, or entities and actors end up in separate senses.
	if (UAISense_Sight* Existing = PerceptionSystem->FindInstantiatedSenseOfClass<UAISense_Sight>())
	{
		CachedSightSense = Existing;
		return Existing;
	}

	// Nothing has instantiated one, which in an entity-only world is the normal case.
	const FAISenseID SenseID = PerceptionSystem->RegisterSenseClass(UAISense_Sight::StaticClass());
	CachedSightSense = Cast<UAISense_Sight>(PerceptionSystem->GetSenseInstance(SenseID));
	return CachedSightSense.Get();
}

void USightProxyRegistry::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	Super::AddReferencedObjects(InThis, Collector);

	USightProxyRegistry* This = CastChecked<USightProxyRegistry>(InThis);
	// Values only. The keys are weak by design, so only the proxies need keeping alive.
	Collector.AddReferencedObjects(This->Perceivables, This);
	Collector.AddReferencedObjects(This->PerceivablesByEntity, This);
	Collector.AddReferencedObjects(This->Observers, This);
}

USightProxyRegistry* USightProxyRegistry::Get(verse::component* Comp)
{
	if (!Comp)
	{
		return nullptr;
	}
	// One registry per world. Cross-simulation pairs are culled per query in USightPerceivable::CanBeSeenFrom.
	if (UWorld* World = Comp->GetWorld())
	{
		return World->GetSubsystem<USightProxyRegistry>();
	}
	return nullptr;
}

bool USightProxyRegistry::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void USightProxyRegistry::OnSenseInstantiated(UAISense& Sense)
{
	UAISense_Sight* Sight = Cast<UAISense_Sight>(&Sense);
	UAISense_Sight* InUse = CachedSightSense.Get();
	if (!Sight || Sight == InUse)
	{
		return;
	}

	// With no sense resolved nothing is registered to move; this is also the broadcast our own RegisterSenseClass raises.
	if (!InUse)
	{
		return;
	}

	// Always deferred: moving registrations mutates arrays a sense update holds pointers into, whoever registered the class.
	PendingMigrationSenses.AddUnique(TWeakObjectPtr<UAISense>(Sight));
	if (!SchedulePendingFlush())
	{
		PendingMigrationSenses.RemoveSingle(TWeakObjectPtr<UAISense>(Sight));
		UE_LOGF(LogSightRegistry, Error,
			"Sight: no world to defer a migration to sense %ls against; every registration stays on the "
			"sense it is already on.",
			*Sight->GetName());
	}
}

void USightProxyRegistry::ApplyMigration(UAISense_Sight* Sight)
{
	UAISense_Sight* InUse = CachedSightSense.Get();

	// The game's subclass wins over a base sense, judged against the sense in use now.
	if (!InUse || Sight == InUse || !Sight->IsA(InUse->GetClass()))
	{
		return;
	}

	UAIPerceptionSystem* PerceptionSystem = UAIPerceptionSystem::GetCurrent(GetWorld());
	if (!PerceptionSystem)
	{
		return;
	}

	TArray<TObjectPtr<USightPerceivable>> Candidates;
	Candidates.Reserve(Perceivables.Num());
	for (const TPair<FObjectKey, TObjectPtr<USightPerceivable>>& Pair : Perceivables)
	{
		if (Pair.Value)
		{
			Candidates.Add(Pair.Value);
		}
	}

	// Listeners come off first. UnregisterTarget closes out whoever is sighting that target.
	for (const TPair<FObjectKey, TObjectPtr<USightObserver>>& Pair : Observers)
	{
		if (USightObserver* Observer = Pair.Value)
		{
			PerceptionSystem->UnregisterListener(Observer);

			// The new sense holds no earlier result, so it could never close these; subscribers see Inactive now, Active on re-acquire.
			Observer->CloseAllSightings(Candidates);
		}
	}

	for (const TObjectPtr<USightPerceivable>& Candidate : Candidates)
	{
		if (USightPerceivable* Perceivable = Candidate)
		{
			if (InUse)
			{
				InUse->UnregisterTarget(FPerceptionTarget::Make(Perceivable).GetId());
			}
			Sight->RegisterTarget(Perceivable);
		}
	}

	for (const TPair<FObjectKey, TObjectPtr<USightObserver>>& Pair : Observers)
	{
		if (USightObserver* Observer = Pair.Value)
		{
			Observer->AdoptSense(Sight->GetSenseID());
			PerceptionSystem->UpdateListener(Observer);
		}
	}

	CachedSightSense = Sight;
	UE_LOGF(LogSightRegistry, Verbose, "Sight registrations moved onto sense %ls (id %u).",
		*Sight->GetName(), Sight->GetSenseID().Index);
}

void USightProxyRegistry::Deinitialize()
{
	// Teardown cannot be deferred, so it relies on never being reached from inside a sense update.
	ensure(SenseCallDepth == 0);

	// Listeners come off before targets. Dropping a target reaches Verse, and the simulation is going away.
	UAIPerceptionSystem* PerceptionSystem = SubscribedPerceptionSystem.Get();
	if (!PerceptionSystem)
	{
		PerceptionSystem = UAIPerceptionSystem::GetCurrent(GetWorld());
	}
	if (PerceptionSystem)
	{
		for (const TPair<FObjectKey, TObjectPtr<USightObserver>>& Pair : Observers)
		{
			if (USightObserver* Observer = Pair.Value)
			{
				PerceptionSystem->UnregisterListener(Observer);
			}
		}
	}
	Observers.Reset();

	// Only an already resolved sense; with none resolved, nothing was ever registered.
	if (UAISense_Sight* Sight = CachedSightSense.Get())
	{
		for (const TPair<FObjectKey, TObjectPtr<USightPerceivable>>& Pair : Perceivables)
		{
			if (USightPerceivable* Perceivable = Pair.Value)
			{
				Sight->UnregisterTarget(FPerceptionTarget::Make(Perceivable).GetId());
			}
		}
	}
	Perceivables.Reset();
	PerceivablesByEntity.Reset();

	// Nothing stays booked past teardown.
	PendingSenseOps.Reset();
	PendingMigrationSenses.Reset();
	bPendingPrune = false;
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(PruneTimerHandle);
	}

	if (UAIPerceptionSystem* Subscribed = SubscribedPerceptionSystem.Get())
	{
		Subscribed->OnSenseInstantiated.Remove(SenseInstantiatedHandle);
	}
	SenseInstantiatedHandle.Reset();
	SubscribedPerceptionSystem.Reset();

	Super::Deinitialize();
}

void USightProxyRegistry::PruneDeadProxiesIfDue()
{
	// A component that dies without unregistering is a fault path, so noticing it late is acceptable.
	if (++RegistrationsSincePrune < PruneInterval)
	{
		return;
	}
	RegistrationsSincePrune = 0;
	PruneDeadProxies();
}

void USightProxyRegistry::PruneDeadProxies()
{
	// Unregisters, so it obeys the same deferral as every other mutating entry point.
	if (SenseCallDepth > 0)
	{
		bPendingPrune = true;
		SchedulePendingFlush();
		return;
	}

	TArray<FObjectKey> DeadEmitters;
	for (const TPair<FObjectKey, TObjectPtr<USightPerceivable>>& Pair : Perceivables)
	{
		if (!Pair.Key.ResolveObjectPtr())
		{
			DeadEmitters.Add(Pair.Key);
		}
	}
	// Only an already resolved sense; resolving here instantiates one.
	UAISense_Sight* PrunedFrom = CachedSightSense.Get();
	for (const FObjectKey& Dead : DeadEmitters)
	{
		TObjectPtr<USightPerceivable> Perceivable;
		if (Perceivables.RemoveAndCopyValue(Dead, Perceivable) && Perceivable)
		{
			UnindexPerceivable(Perceivable);
			if (PrunedFrom)
			{
				PrunedFrom->UnregisterTarget(FPerceptionTarget::Make(Perceivable).GetId());
			}
			UE_LOGF(LogSightRegistry, Warning,
				"Pruned a sight emitter that was destroyed without unregistering. Its OnEndSimulation did not "
				"release the registration, so the sense held a dead target until now.");
		}
	}

	TArray<FObjectKey> DeadDetectors;
	for (const TPair<FObjectKey, TObjectPtr<USightObserver>>& Pair : Observers)
	{
		if (!Pair.Key.ResolveObjectPtr())
		{
			DeadDetectors.Add(Pair.Key);
		}
	}
	for (const FObjectKey& Dead : DeadDetectors)
	{
		TObjectPtr<USightObserver> Observer;
		if (Observers.RemoveAndCopyValue(Dead, Observer) && Observer)
		{
			if (UAIPerceptionSystem* PerceptionSystem = UAIPerceptionSystem::GetCurrent(GetWorld()))
			{
				PerceptionSystem->UnregisterListener(Observer);
			}
			UE_LOGF(LogSightRegistry, Warning,
				"Pruned a sight detector that was destroyed without unregistering. Its OnEndSimulation did not "
				"release the registration, so the sense held a dead listener until now.");
		}
	}
}

USightProxyRegistry::FSenseCallScope::FSenseCallScope(USightProxyRegistry* InRegistry)
	: Registry(InRegistry)
{
	if (USightProxyRegistry* Reg = Registry.Get())
	{
		++Reg->SenseCallDepth;
	}
}

USightProxyRegistry::FSenseCallScope::~FSenseCallScope()
{
	if (USightProxyRegistry* Reg = Registry.Get())
	{
		--Reg->SenseCallDepth;
	}
}

void USightProxyRegistry::EnsurePruneTimer()
{
	if (PruneTimerHandle.IsValid())
	{
		return;
	}

	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	// Registration traffic alone leaves this idle: a map with few components never reaches PruneInterval.
	World->GetTimerManager().SetTimer(PruneTimerHandle, FTimerDelegate::CreateWeakLambda(this, [this]()
	{
		PruneDeadProxies();
	}), PruneIntervalSeconds, /*bLoop*/ true);
}

bool USightProxyRegistry::ShouldDefer(verse::component* Comp) const
{
	if (SenseCallDepth > 0)
	{
		return true;
	}

	// Behind queued work for the same component; the maps do not reflect the queue.
	for (const FPendingSenseOp& Op : PendingSenseOps)
	{
		if (Op.Key == FObjectKey(Comp))
		{
			return true;
		}
	}
	return false;
}

bool USightProxyRegistry::QueueSenseOp(verse::component* Comp, bool bRegister, bool bEmitter)
{
	// Only an already resolved sense; resolving instantiates one, whose broadcast migrates registrations.
	if (bRegister && !CachedSightSense.Get())
	{
		UE_LOGF(LogSightRegistry, Warning,
			"Sight component %ls: no sight sense resolved yet, so its registration cannot be deferred; it "
			"perceives nothing until something registers it again.",
			*Comp->GetName());
		return false;
	}

	PendingSenseOps.Add({Comp, FObjectKey(Comp), bRegister, bEmitter});
	if (!SchedulePendingFlush())
	{
		PendingSenseOps.Pop();
		UE_LOGF(LogSightRegistry, Error,
			"Sight component %ls: no world to drain a deferred registration against; it is dropped.",
			*Comp->GetName());
		return false;
	}
	return true;
}

bool USightProxyRegistry::SchedulePendingFlush()
{
	if (bPendingFlushScheduled)
	{
		return true;
	}

	UWorld* World = GetWorld();
	if (!World)
	{
		return false;
	}

	bPendingFlushScheduled = true;
	World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this, [this]()
	{
		bPendingFlushScheduled = false;
		FlushPendingSenseOps();
	}));
	return true;
}

void USightProxyRegistry::FlushPendingSenseOps()
{
	// Still inside an update: everything stays queued for the next tick.
	if (SenseCallDepth > 0)
	{
		SchedulePendingFlush();
		return;
	}

	// Migrations settle first, in arrival order, each judged against the sense the previous one left in use.
	TArray<TWeakObjectPtr<UAISense>> Migrating = MoveTemp(PendingMigrationSenses);
	PendingMigrationSenses.Reset();
	for (const TWeakObjectPtr<UAISense>& PendingSense : Migrating)
	{
		if (UAISense_Sight* Sense = Cast<UAISense_Sight>(PendingSense.Get()))
		{
			ApplyMigration(Sense);
		}
	}

	// Taken by value: applying one can queue another, and that one belongs to the next flush.
	TArray<FPendingSenseOp> Ops = MoveTemp(PendingSenseOps);
	PendingSenseOps.Reset();

	if (bPendingPrune)
	{
		bPendingPrune = false;
		PruneDeadProxies();
	}

	for (const FPendingSenseOp& Op : Ops)
	{
		// An unregistration needs only the key, so it still applies once its component has died.
		if (!Op.bRegister)
		{
			if (Op.bEmitter)
			{
				UnregisterEmitterByKey(Op.Key);
			}
			else
			{
				UnregisterDetectorByKey(Op.Key);
			}
			continue;
		}

		verse::component* Comp = Op.Component.Get();
		if (!Comp)
		{
			continue;
		}

		// Verse latched this as enrolled when it was queued, and nothing retries.
		if (Op.bEmitter && !RegisterEmitter(Comp))
		{
			UE_LOGF(LogSightRegistry, Error,
				"Sight emitter %ls: deferred registration failed; it will perceive nothing.",
				*Comp->GetName());
		}
		else if (!Op.bEmitter && !RegisterDetector(Comp))
		{
			UE_LOGF(LogSightRegistry, Error,
				"Sight detector %ls: deferred registration failed; it will perceive nothing.",
				*Comp->GetName());
		}
	}
}

bool USightProxyRegistry::RegisterEmitter(verse::component* Emitter)
{
	if (!Emitter)
	{
		return false;
	}

	// Ahead of the prune: the sweep unregisters, which is the mutation the deferral holds back.
	if (ShouldDefer(Emitter))
	{
		return QueueSenseOp(Emitter, /*bRegister*/ true, /*bEmitter*/ true);
	}

	PruneDeadProxiesIfDue();

	if (Perceivables.Contains(FObjectKey(Emitter)))
	{
		return true;
	}

	UAISense_Sight* Sight = ResolveSightSense();
	if (!Sight)
	{
		UE_LOGF(LogSightRegistry, Warning,
			"Sight emitter %ls: no sight sense in this world; the emitter will not be perceivable.",
			*Emitter->GetName());
		return false;
	}

	USightPerceivable* Perceivable = NewObject<USightPerceivable>(this);
	Perceivable->Initialize(Emitter);
	Perceivables.Add(FObjectKey(Emitter), Perceivable);
	IndexPerceivableByEntity(Emitter, Perceivable);
	Sight->RegisterTarget(Perceivable);
	UE_LOGF(LogSightRegistry, Verbose, "Sight emitter %ls registered as a target on sense %ls (id %u).",
		*Emitter->GetName(), *Sight->GetName(), Sight->GetSenseID().Index);
	EnsurePruneTimer();
	return true;
}

void USightProxyRegistry::UnregisterEmitter(verse::component* Emitter)
{
	if (!Emitter)
	{
		return;
	}

	if (ShouldDefer(Emitter))
	{
		if (!QueueSenseOp(Emitter, /*bRegister*/ false, /*bEmitter*/ true))
		{
			// Verse has already dropped its registration, so nothing retries and the proxy stays a target.
			UE_LOGF(LogSightRegistry, Error,
				"Sight emitter %ls: unregistration could not be queued; it stays a sight target.",
				*Emitter->GetName());
		}
		return;
	}

	UnregisterEmitterByKey(FObjectKey(Emitter));
}

void USightProxyRegistry::UnregisterEmitterByKey(FObjectKey Key)
{
	TObjectPtr<USightPerceivable> Perceivable;
	if (!Perceivables.RemoveAndCopyValue(Key, Perceivable) || !Perceivable)
	{
		return;
	}

	UnindexPerceivable(Perceivable);

	// Only an already resolved sense, as the prune and teardown paths do; resolving mints an empty one.
	if (UAISense_Sight* Sight = CachedSightSense.Get())
	{
		// Also closes out any listener currently sighting it.
		Sight->UnregisterTarget(FPerceptionTarget::Make(Perceivable).GetId());
	}
}

bool USightProxyRegistry::RegisterDetector(verse::component* Detector)
{
	if (!Detector)
	{
		return false;
	}

	if (ShouldDefer(Detector))
	{
		return QueueSenseOp(Detector, /*bRegister*/ true, /*bEmitter*/ false);
	}

	PruneDeadProxiesIfDue();

	if (Observers.Contains(FObjectKey(Detector)))
	{
		return true;
	}

	UAIPerceptionSystem* PerceptionSystem = UAIPerceptionSystem::GetCurrent(GetWorld());
	UAISense_Sight* Sight = ResolveSightSense();
	if (!PerceptionSystem || !Sight)
	{
		UE_LOGF(LogSightRegistry, Warning,
			"Sight detector %ls: no perception system or sight sense in this world; the detector will perceive nothing.",
			*Detector->GetName());
		return false;
	}

	// The listener must advertise the id of the live sense instance, not of a sense class it resembles.
	USightObserver* Observer = NewObject<USightObserver>(this);
	Observer->Initialize(Detector, Sight->GetSenseID());
	Observers.Add(FObjectKey(Detector), Observer);
	// UpdateListener is the register-or-update path. It mints the listener id on first call.
	PerceptionSystem->UpdateListener(Observer);
	UE_LOGF(LogSightRegistry, Verbose, "Sight detector %ls registered as listener %u on sense %ls (id %u).",
		*Detector->GetName(), Observer->GetListenerId().Index, *Sight->GetName(), Sight->GetSenseID().Index);
	EnsurePruneTimer();
	return true;
}

void USightProxyRegistry::UnregisterDetector(verse::component* Detector)
{
	if (!Detector)
	{
		return;
	}

	if (ShouldDefer(Detector))
	{
		if (!QueueSenseOp(Detector, /*bRegister*/ false, /*bEmitter*/ false))
		{
			// Verse has already dropped its registration, so nothing retries and the proxy stays a listener.
			UE_LOGF(LogSightRegistry, Error,
				"Sight detector %ls: unregistration could not be queued; it stays a sight listener.",
				*Detector->GetName());
		}
		return;
	}

	UnregisterDetectorByKey(FObjectKey(Detector));
}

void USightProxyRegistry::UnregisterDetectorByKey(FObjectKey Key)
{
	TObjectPtr<USightObserver> Observer;
	if (!Observers.RemoveAndCopyValue(Key, Observer) || !Observer)
	{
		return;
	}

	// Sightings are not closed here: the Verse detector ends the ones it delivered when it leaves.
	if (UAIPerceptionSystem* PerceptionSystem = UAIPerceptionSystem::GetCurrent(GetWorld()))
	{
		PerceptionSystem->UnregisterListener(Observer);
	}
}

USightPerceivable* USightProxyRegistry::FindPerceivableForEntity(const verse::entity* Entity) const
{
	if (!Entity)
	{
		return nullptr;
	}
	const TObjectPtr<USightPerceivable>* Found = PerceivablesByEntity.Find(FObjectKey(Entity));
	return Found ? *Found : nullptr;
}

void USightProxyRegistry::IndexPerceivableByEntity(verse::component* Emitter, USightPerceivable* Perceivable)
{
	if (const verse::entity* Entity = Emitter->GetEntity())
	{
		// First emitter on an entity wins.
		PerceivablesByEntity.FindOrAdd(FObjectKey(Entity), Perceivable);
	}
}

void USightProxyRegistry::UnindexPerceivable(const USightPerceivable* Perceivable)
{
	if (!Perceivable)
	{
		return;
	}

	// The emitter is reachable on the ordinary path; on the prune path it has died, so the key is found by value.
	FObjectKey EntityKey;
	const verse::component* EmitterComp = Perceivable->GetEmitterComponent();
	if (const verse::entity* Entity = EmitterComp ? EmitterComp->GetEntity() : nullptr)
	{
		EntityKey = FObjectKey(Entity);
		if (PerceivablesByEntity.FindRef(EntityKey) != Perceivable)
		{
			return;
		}
	}
	else
	{
		const FObjectKey* Found = nullptr;
		for (const TPair<FObjectKey, TObjectPtr<USightPerceivable>>& Pair : PerceivablesByEntity)
		{
			if (Pair.Value == Perceivable)
			{
				Found = &Pair.Key;
				break;
			}
		}
		if (!Found)
		{
			return;
		}
		EntityKey = *Found;
	}

	PerceivablesByEntity.Remove(EntityKey);

	// Another emitter may share the entity, so the entry is re-pointed. Off the query path.
	for (const TPair<FObjectKey, TObjectPtr<USightPerceivable>>& Pair : Perceivables)
	{
		const verse::component* Other = Pair.Value ? Pair.Value->GetEmitterComponent() : nullptr;
		if (Other)
		{
			if (Pair.Value != Perceivable && FObjectKey(Other->GetEntity()) == EntityKey)
			{
				PerceivablesByEntity.Add(EntityKey, Pair.Value);
				return;
			}
		}
	}
}

USightObserver* USightProxyRegistry::FindObserver(verse::component* Detector) const
{
	const TObjectPtr<USightObserver>* Found = Detector ? Observers.Find(FObjectKey(Detector)) : nullptr;
	return Found ? *Found : nullptr;
}

