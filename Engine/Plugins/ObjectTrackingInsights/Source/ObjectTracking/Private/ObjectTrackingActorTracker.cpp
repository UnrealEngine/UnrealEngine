// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ObjectTrackingActorTracker.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ObjectTrackingActorTracker)

#if UE_TRACE_OBJECT_TRACKING_ENABLED

#include "Engine/Level.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#include "Misc/PackageName.h"
#include "ObjectTrace.h"
#include "UObject/Class.h"
#include "UObject/Package.h"

static int32 GObjectTrackingMaxUpdatePerFrame = 200;
static FAutoConsoleVariableRef CVarObjectTrackingMaxUpdatePerFrame(
	TEXT("Trace.ObjectTracking.MaxLocationUpdatesPerFrame"),
	GObjectTrackingMaxUpdatePerFrame,
	TEXT("Maximum number of objects positions updated per frame. Values <= 0 is unlimited."));

namespace ObjectTrackingRules
{
	static TMap<uint32, TArray<FResolvedRule>> GRuleSets;
	static uint32 GNextRuleSetHandle = 1;

	// Incremented on ruleset changes
	static uint32 GRuleSetSerial = 0;

	uint32 RegisterRuleSet(TArray<FResolvedRule> InRules)
	{
		check(IsInGameThread());
		const uint32 Handle = GNextRuleSetHandle++;
		GRuleSets.Add(Handle, MoveTemp(InRules));
		++GRuleSetSerial;
		return Handle;
	}

	void UnregisterRuleSet(uint32 InHandle)
	{
		check(IsInGameThread());
		if (GRuleSets.Remove(InHandle) > 0)
		{
			++GRuleSetSerial;
		}
	}

	void GetActiveRules(TArray<FResolvedRule>& OutRules)
	{
		OutRules.Reset();
		for (const TPair<uint32, TArray<FResolvedRule>>& Pair : GRuleSets)
		{
			OutRules.Append(Pair.Value);
		}
	}

	uint32 GetSerial()
	{
		return GRuleSetSerial;
	}
}

#endif // UE_TRACE_OBJECT_TRACKING_ENABLED

bool UObjectTrackingActorTracker::ShouldCreateSubsystem(UObject* Outer) const
{
#if UE_TRACE_OBJECT_TRACKING_ENABLED
	const UWorld* World = Cast<UWorld>(Outer);
	if (!World)
	{
		return false;
	}

	if (FPackageName::IsTempPackage(World->GetPackage()->GetName()))
	{
		return false;
	}

	// Always create for eligible worlds so tracking can be toggled on at runtime.
	// The subsystem stays idle until a game feature action registers rules and the channel is active.
	return Super::ShouldCreateSubsystem(Outer);
#else
	return false;
#endif
}

bool UObjectTrackingActorTracker::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

#if UE_TRACE_OBJECT_TRACKING_ENABLED

void UObjectTrackingActorTracker::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	PostActorTickHandle = FWorldDelegates::OnWorldPostActorTick.AddUObject(this, &UObjectTrackingActorTracker::OnWorldPostActorTick);
}

void UObjectTrackingActorTracker::Deinitialize()
{
	FWorldDelegates::OnWorldPostActorTick.Remove(PostActorTickHandle);
	PostActorTickHandle.Reset();

	UnbindActorHandlers(GetWorld());

	// No need to unregister individual actors here, WorldEnd will inform the analyzer that they are all gone.
	TrackedActors.Empty();

	Super::Deinitialize();
}

void UObjectTrackingActorTracker::OnWorldPostActorTick(UWorld* InWorld, ELevelTick InTickType, float InDeltaSeconds)
{
	if (InWorld != GetWorld())
	{
		return;
	}

	if (!FObjectTrackingTrace::IsTracing())
	{
		if (SpawnedHandle.IsValid())
		{
			// Channel off, clear everything
			StopTracking();
		}
		return;
	}

	if (ObjectTrackingRules::GetSerial() != CachedRulesSerial)
	{
		// Rules changed, or channel just turned on.
		ApplyRules();
	}

	if (TrackedActors.Num() == 0)
	{
		return;
	}

	UpdateActorPositions();
}

void UObjectTrackingActorTracker::StopTracking()
{
	UWorld* World = GetWorld();

	UnbindActorHandlers(World);

	for (TMap<uint64, FTrackedActor>::TIterator It(TrackedActors); It; ++It)
	{
		if (!It.Value().bManuallyRegistered)
		{
			UE_TRACE_OBJECT_UNREGISTER(World, It.Key());
			It.RemoveCurrent();
		}
	}
	UpdateCursor = 0;

	// Clear CachedRulesSerial to force ApplyRules to rebuild the set when tracing turns back on
	CachedRulesSerial = MAX_uint32;
}

const ObjectTrackingRules::FResolvedRule* UObjectTrackingActorTracker::MatchRule(const AActor* InActor) const
{
	const ObjectTrackingRules::FResolvedRule* Best = nullptr;
	const UClass* BestClass = nullptr;
	for (const ObjectTrackingRules::FResolvedRule& Rule : ActiveRules)
	{
		// If ActorClass is not loaded, Get() returns null, which is safe to ignore since InActor can't be a child of an unloaded class.
		const UClass* Class = Rule.ActorClass.Get();
		if (!Class || !InActor->IsA(Class))
		{
			continue;
		}

		// Return the most specific applicable rule (e.g. a Pawn rule wins over an Actor rule). 
		if (!Best || Class->IsChildOf(BestClass))
		{
			Best = &Rule;
			BestClass = Class;
		}
	}
	return Best;
}

void UObjectTrackingActorTracker::TrackActor(const AActor* InActor, const float SamplingDistance, const FStringView Category, const TOptional<FStringView> Name /*= TOptional<FStringView>{}*/)
{
	TrackActorInternal(InActor, SamplingDistance, Category, Name, true);
}

TOptional<uint64> UObjectTrackingActorTracker::TrackActorFromRule(const AActor* InActor, const ObjectTrackingRules::FResolvedRule& InRule)
{
	return TrackActorInternal(InActor, InRule.SamplingDistance, InRule.Category);
}

TOptional<uint64> UObjectTrackingActorTracker::TrackActorInternal(const AActor* InActor, const float SamplingDistance, const FStringView Category, const TOptional<FStringView> Name, const bool bIsExternal)
{
	if (!InActor)
	{
		return {};
	}

	const uint64 ObjectId = FObjectTrace::GetObjectId(InActor);

	FTrackedActor& TrackedActor = TrackedActors.FindOrAdd(ObjectId);
	if (TrackedActor.bManuallyRegistered && !bIsExternal)
	{
		return {}; // Trying to auto-register an Actor that was already manually registered, skip the automatic registration
	}

	TrackedActor.Actor = InActor;
	TrackedActor.Category = Category;
	TrackedActor.SamplingDistanceSq = SamplingDistance * SamplingDistance;
	TrackedActor.bManuallyRegistered |= bIsExternal;

	UE_TRACE_OBJECT_REGISTER(GetWorld(), ObjectId, Name.IsSet() ? Name.GetValue() : InActor->GetName(), Category);

	return ObjectId;
}

void UObjectTrackingActorTracker::ConsiderActor(const AActor* InActor)
{
	if (!IsValid(InActor))
	{
		return;
	}

	if (const ObjectTrackingRules::FResolvedRule* Rule = MatchRule(InActor))
	{
		TrackActorFromRule(InActor, *Rule);
	}
}

void UObjectTrackingActorTracker::RemoveTrackedActor(uint64 InObjectId)
{
	if (TrackedActors.Remove(InObjectId) > 0)
	{
		UE_TRACE_OBJECT_UNREGISTER(GetWorld(), InObjectId);
	}
}

void UObjectTrackingActorTracker::OnActorSpawned(AActor* InActor)
{
	ConsiderActor(InActor);
}

void UObjectTrackingActorTracker::OnActorDestroyed(AActor* InActor)
{
	if (InActor)
	{
		RemoveTrackedActor(FObjectTrace::GetObjectId(InActor));
	}
}

void UObjectTrackingActorTracker::OnLevelAddedToWorld(ULevel* InLevel, UWorld* InWorld)
{
	if (InWorld != GetWorld() || !InLevel)
	{
		return;
	}

	// These placed actors won't call OnActorSpawned, consider them here.
	for (AActor* Actor : InLevel->Actors)
	{
		ConsiderActor(Actor);
	}
}

void UObjectTrackingActorTracker::OnPreLevelRemovedFromWorld(ULevel* InLevel, UWorld* InWorld)
{
	if (!InLevel)
	{
		return;
	}

	if (InWorld != GetWorld())
	{
		return; // Level being removed from a different world. Ignore it.
	}

	// Unloading a level will remove its placed Actors without calling OnActorDestroyed, need to unregister them here.
	for (AActor* Actor : InLevel->Actors)
	{
		if (Actor)
		{
			RemoveTrackedActor(FObjectTrace::GetObjectId(Actor));
		}
	}
}

void UObjectTrackingActorTracker::BindActorHandlers(UWorld* InWorld)
{
	if (SpawnedHandle.IsValid())
	{
		return;
	}

	SpawnedHandle = InWorld->AddOnActorSpawnedHandler(FOnActorSpawned::FDelegate::CreateUObject(this, &UObjectTrackingActorTracker::OnActorSpawned));
	DestroyedHandle = InWorld->AddOnActorDestroyedHandler(FOnActorDestroyed::FDelegate::CreateUObject(this, &UObjectTrackingActorTracker::OnActorDestroyed));
	LevelAddedHandle = FWorldDelegates::LevelAddedToWorld.AddUObject(this, &UObjectTrackingActorTracker::OnLevelAddedToWorld);
	LevelRemovedHandle = FWorldDelegates::PreLevelRemovedFromWorld.AddUObject(this, &UObjectTrackingActorTracker::OnPreLevelRemovedFromWorld);
}

void UObjectTrackingActorTracker::UnbindActorHandlers(UWorld* InWorld)
{
	if (SpawnedHandle.IsValid())
	{
		InWorld->RemoveOnActorSpawnedHandler(SpawnedHandle);
		InWorld->RemoveOnActorDestroyedHandler(DestroyedHandle);
		SpawnedHandle.Reset();
		DestroyedHandle.Reset();
	}

	if (LevelAddedHandle.IsValid())
	{
		FWorldDelegates::LevelAddedToWorld.Remove(LevelAddedHandle);
		LevelAddedHandle.Reset();
	}

	if (LevelRemovedHandle.IsValid())
	{
		FWorldDelegates::PreLevelRemovedFromWorld.Remove(LevelRemovedHandle);
		LevelRemovedHandle.Reset();
	}
}

void UObjectTrackingActorTracker::ApplyRules()
{
	CachedRulesSerial = ObjectTrackingRules::GetSerial();
	ObjectTrackingRules::GetActiveRules(ActiveRules);

	UWorld* World = GetWorld();

	// Watch for actor add/remove only while there are rules to match against.
	if (ActiveRules.Num() > 0)
	{
		BindActorHandlers(World);
	}
	else
	{
		UnbindActorHandlers(World);

		// No active rules: unregister every auto-added actor and skip the full-world sweep below.
		for (TMap<uint64, FTrackedActor>::TIterator It(TrackedActors); It; ++It)
		{
			if (!It.Value().bManuallyRegistered)
			{
				UE_TRACE_OBJECT_UNREGISTER(World, It.Key());
				It.RemoveCurrent();
			}
		}
		return;
	}

	// Reconcile the tracked actors against the new rules with one sweep: refresh survivors, add newly-covered actors.
	TSet<uint64> MatchedActors;
	MatchedActors.Reserve(TrackedActors.Num());
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		AActor* Actor = *It;
		if (!IsValid(Actor))
		{
			continue;
		}

		const ObjectTrackingRules::FResolvedRule* MatchedRule = MatchRule(Actor);
		if (!MatchedRule)
		{
			continue;
		}

		if (const TOptional<uint64> ObjectId = TrackActorFromRule(Actor, *MatchedRule))
		{
			MatchedActors.Add(*ObjectId);
		}
	}

	// Unregister actors no longer covered by any rule
	for (TMap<uint64, FTrackedActor>::TIterator It(TrackedActors); It; ++It)
	{
		if (It.Value().bManuallyRegistered)
		{
			continue; // Don't auto-remove Actors that were manually registered by an external caller
		}

		if (!MatchedActors.Contains(It.Key()))
		{
			UE_TRACE_OBJECT_UNREGISTER(World, It.Key());
			It.RemoveCurrent();
		}
	}
}

void UObjectTrackingActorTracker::UpdateActorPositions()
{
	UWorld* World = GetWorld();

	const uint32 NumTrackedActors = TrackedActors.Num();
	if (NumTrackedActors == 0)
	{
		UpdateCursor = 0;
		return;
	}

	// Cap the number of updates per frame
	// TMap order is not stable, so objects could skip turns after removals, but under normal use, they'll be reached in reasonable time.
	const uint32 MaxThisFrame = GObjectTrackingMaxUpdatePerFrame > 0 ? FMath::Min(uint32(GObjectTrackingMaxUpdatePerFrame), NumTrackedActors) : NumTrackedActors;
	const uint32 Start = UpdateCursor % NumTrackedActors;

	int32 Index = 0;
	for (TMap<uint64, FTrackedActor>::TIterator It(TrackedActors); It; ++It, ++Index)
	{
		const uint64 ObjectId = It.Key();
		FTrackedActor& TrackedActor = It.Value();

		const AActor* Actor = TrackedActor.Actor.Get();
		if (!Actor)
		{
			// Actors should normally be removed through OnActorDestroyed or OnPreLevelRemovedFromWorld. Clean up if something slips through.
			UE_TRACE_OBJECT_UNREGISTER(World, ObjectId);
			It.RemoveCurrent();
			continue;
		}

		// Each frame we update a sliding window of MaxThisFrame actors, beginning at Start and wrapping back to the
		// front once we reach the end of the set. OffsetFromStart is this actor's distance from Start in that
		// wrap-around order; actors at offset MaxThisFrame or beyond fall outside the window and are skipped this frame.
		const uint32 OffsetFromStart = (Index - Start + NumTrackedActors) % NumTrackedActors;
		if (OffsetFromStart >= MaxThisFrame)
		{
			continue;
		}

		const FVector Location = Actor->GetActorLocation();
		if (!TrackedActor.bHasSample || FVector::DistSquared(Location, TrackedActor.LastSampledLocation) >= TrackedActor.SamplingDistanceSq)
		{
			UE_TRACE_OBJECT_LOCATION(World, ObjectId, Location);
			TrackedActor.LastSampledLocation = Location;
			TrackedActor.bHasSample = true;
		}
	}

	// Advance the round-robin cursor.
	UpdateCursor = (TrackedActors.Num() == 0) ? 0 : (Start + MaxThisFrame) % NumTrackedActors;
}

#endif // UE_TRACE_OBJECT_TRACKING_ENABLED
