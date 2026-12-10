// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Relevancy/TakeRecorderWorldActorsRelevancyMonitor.h"

#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "EngineDefines.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "Logging/LogMacros.h"
#include "Math/Box.h"
#include "Math/Color.h"
#include "Misc/Optional.h"
#include "ProfilingDebugging/CountersTrace.h"
#include "Relevancy/TakeRecorderRelevancyRuleSet.h"
#include "Relevancy/TakeRecorderRelevancyRuleSetActor.h"
#include "TakeRecorderRelevantActorEmptyIncludeBehavior.h"
#include "TakesCoreLog.h"
#include "Templates/Casts.h"
#include "Trace/TakeSourcesTracing.h"
#include "UObject/Class.h"
#include "UObject/UObjectBaseUtility.h"

#if UE_ENABLE_DEBUG_DRAWING
#include "Debug/DebugDrawService.h"
#include "DrawDebugHelpers.h"
#include "Engine/Canvas.h"
#include "GameFramework/PlayerController.h"
#include "ShowFlags.h"
#endif // UE_ENABLE_DEBUG_DRAWING

TRACE_DECLARE_INT_COUNTER(TakeRecorderRelevancy_PendingSpawnKeys, TEXT("TakeRecorderRelevancy/PendingSpawnKeys"));
TRACE_DECLARE_MEMORY_COUNTER(TakeRecorderRelevancy_PendingSpawnKeysMemory, TEXT("TakeRecorderRelevancy/PendingSpawnKeysMemory"));
TRACE_DECLARE_INT_COUNTER(TakeRecorderRelevancy_SpawnedActorKeys, TEXT("TakeRecorderRelevancy/SpawnedActorKeys"));
TRACE_DECLARE_MEMORY_COUNTER(TakeRecorderRelevancy_SpawnedActorKeysMemory, TEXT("TakeRecorderRelevancy/SpawnedActorKeysMemory"));

namespace UE::TakesCore
{

namespace Private
{

/** Entries of each key set checked per update when sweeping for actors that no longer exist. */
static constexpr int32 KeySweepBudgetPerUpdate = 64;

#if UE_ENABLE_DEBUG_DRAWING

static TCustomShowFlag<> RelevantActorsShowFlag(FTakeRecorderWorldActorsRelevancyMonitor::ShowFlagName, false, SFG_Developer, NSLOCTEXT("UnrealEd", "RelevantActorsShowFlag", "Take Recorder Relevant Actors"));

static const FColor DebugRelevantColor = FColor::Cyan;

/**
 * Resolves the world-space bounds of an object that may be an actor or a scene component.
 *
 * @param InObject	Object to query. Anything without bounds yields an unset result.
 * @return World bounds, or an unset optional if the object has no valid bounds.
 */
static TOptional<FBox> GetWorldBounds(const UObject* InObject)
{
	if (const AActor* Actor = Cast<AActor>(InObject))
	{
		const FBox ActorBounds = Actor->GetComponentsBoundingBox(true);
		if (ActorBounds.IsValid)
		{
			return ActorBounds;
		}
	}
	else if (const USceneComponent* SceneComponent = Cast<USceneComponent>(InObject))
	{
		return SceneComponent->Bounds.GetBox();
	}

	return {};
}

#endif // UE_ENABLE_DEBUG_DRAWING

/** @return True if InClass is one of, or a child of any of, the classes in InClassSet. */
static bool ClassIsChildOfClassSet(const UClass& InClass, const TSet<TSubclassOf<AActor>>& InClassSet)
{
	for (const TSubclassOf<AActor>& Subclass : InClassSet)
	{
		if (InClass.IsChildOf(Subclass))
		{
			return true;
		}
	}

	return false;
}

/** @return A copy of InClassSet without null entries. */
static TSet<TSubclassOf<AActor>> WithoutNullClasses(const TSet<TSubclassOf<AActor>>& InClassSet)
{
	TSet<TSubclassOf<AActor>> Result;
	Result.Reserve(InClassSet.Num());
	for (const TSubclassOf<AActor>& Subclass : InClassSet)
	{
		if (Subclass)
		{
			Result.Add(Subclass);
		}
	}

	return Result;
}

} // namespace Private

FTakeRecorderWorldActorsRelevancyMonitor::FTakeRecorderWorldActorsRelevancyMonitor(const FTakeRecorderRelevancyMonitorSettings& InSettings)
	: FTakeRecorderRelevancyMonitor(InSettings)
{
}

FTakeRecorderWorldActorsRelevancyMonitor::~FTakeRecorderWorldActorsRelevancyMonitor()
{
	// The world may already be marked for destruction, but its delegates can still hold this monitor.
	constexpr bool bEvenIfPendingKill = true;
	if (UWorld* MonitoredWorld = GetMonitoredWorld().Get(bEvenIfPendingKill))
	{
		if (PostRegisterHandle.IsValid())
		{
			MonitoredWorld->RemoveOnPostRegisterAllActorComponentsHandler(PostRegisterHandle);
		}

		if (PreUnregisterHandle.IsValid())
		{
			MonitoredWorld->RemoveOnPreUnregisterAllActorComponentsHandler(PreUnregisterHandle);
		}

		if (PreSpawnHandle.IsValid())
		{
			MonitoredWorld->RemoveOnActorPreSpawnInitialization(PreSpawnHandle);
		}

		if (SpawnedHandle.IsValid())
		{
			MonitoredWorld->RemoveOnActorSpawnedHandler(SpawnedHandle);
		}

		if (DestroyedHandle.IsValid())
		{
			MonitoredWorld->RemoveOnActorDestroyedHandler(DestroyedHandle);
		}
	}

	PostRegisterHandle.Reset();
	PreUnregisterHandle.Reset();
	PreSpawnHandle.Reset();
	SpawnedHandle.Reset();
	DestroyedHandle.Reset();

#if UE_ENABLE_DEBUG_DRAWING
	if (OnDebugDrawRelevantActorsDelegateHandle.IsValid())
	{
		UDebugDrawService::Unregister(OnDebugDrawRelevantActorsDelegateHandle);
		OnDebugDrawRelevantActorsDelegateHandle.Reset();
	}
#endif // UE_ENABLE_DEBUG_DRAWING
}

TArray<AActor*> FTakeRecorderWorldActorsRelevancyMonitor::Initialize(
	UWorld& InWorld,
	TConstArrayView<FTakeRecorderRelevancyRuleSet> InRuleSets,
	const FClassFilter& InClassFilter,
	ETakeRecorderRelevancyCandidateFlags InCandidateFlags)
{
	UE_SCOPED_TAKESOURCES_TRACE(FTakeRecorderWorldActorsRelevancyMonitor::Initialize);

	if (!InitializeRuleSets(InWorld, InRuleSets))
	{
		UE_LOGF(LogTakesCore, Warning, "Relevancy monitor: rule sets could not be initialized for world '%ls', so no actor will be monitored.", *InWorld.GetPathName());
		return {};
	}

	CandidateFlags = InCandidateFlags;
	if (CandidateFlags == ETakeRecorderRelevancyCandidateFlags::None)
	{
		return {};
	}

	ClassEvaluator.Reset(InClassFilter);

	TArray<AActor*> RelevantActors;
	if (EnumHasAnyFlags(CandidateFlags, ETakeRecorderRelevancyCandidateFlags::Existing))
	{
		ClassEvaluator.ForEachPermittedActor(InWorld, [this](AActor* InActor)
			{
				AddCandidate(*InActor);
			});

		const TArray<UObject*> RelevantCandidates = EvaluateInitialCandidates();

		RelevantActors.Reserve(RelevantCandidates.Num());
		for (UObject* Candidate : RelevantCandidates)
		{
			RelevantActors.Add(CastChecked<AActor>(Candidate));
		}
	}

	PostRegisterHandle = InWorld.AddOnPostRegisterAllActorComponentsHandler(
		FOnPostRegisterAllActorComponents::FDelegate::CreateRaw(this, &FTakeRecorderWorldActorsRelevancyMonitor::HandleActorRegistered));
	PreUnregisterHandle = InWorld.AddOnPreUnregisterAllActorComponentsHandler(
		FOnPreUnregisterAllActorComponents::FDelegate::CreateRaw(this, &FTakeRecorderWorldActorsRelevancyMonitor::HandleActorUnregistered));
	PreSpawnHandle = InWorld.AddOnActorPreSpawnInitialization(
		FOnActorSpawned::FDelegate::CreateRaw(this, &FTakeRecorderWorldActorsRelevancyMonitor::HandleActorPreSpawn));
	SpawnedHandle = InWorld.AddOnActorSpawnedHandler(
		FOnActorSpawned::FDelegate::CreateRaw(this, &FTakeRecorderWorldActorsRelevancyMonitor::HandleActorSpawned));
	DestroyedHandle = InWorld.AddOnActorDestroyedHandler(
		FOnActorDestroyed::FDelegate::CreateRaw(this, &FTakeRecorderWorldActorsRelevancyMonitor::HandleActorDestroyed));

#if UE_ENABLE_DEBUG_DRAWING
	OnDebugDrawRelevantActorsDelegateHandle = UDebugDrawService::Register(ShowFlagName, FDebugDrawDelegate::CreateRaw(this, &FTakeRecorderWorldActorsRelevancyMonitor::OnDebugDrawRelevantActors));
#endif // UE_ENABLE_DEBUG_DRAWING

	return RelevantActors;
}

void FTakeRecorderWorldActorsRelevancyMonitor::Update()
{
	UE_SCOPED_TAKESOURCES_TRACE(FTakeRecorderWorldActorsRelevancyMonitor::Update);
	FTakeRecorderRelevancyMonitor::Update();

	PendingSpawnKeys.Sweep(Private::KeySweepBudgetPerUpdate);
	SpawnedActorKeys.Sweep(Private::KeySweepBudgetPerUpdate);

	// At most one set per update, so reclaiming never costs more than one set's size in a frame.
	if (PendingSpawnKeys.NeedsReclaim())
	{
		PendingSpawnKeys.Reclaim();
	}
	else if (SpawnedActorKeys.NeedsReclaim())
	{
		SpawnedActorKeys.Reclaim();
	}

	TRACE_COUNTER_SET(TakeRecorderRelevancy_PendingSpawnKeys, PendingSpawnKeys.Num());
	TRACE_COUNTER_SET(TakeRecorderRelevancy_PendingSpawnKeysMemory, PendingSpawnKeys.GetAllocatedSize());
	TRACE_COUNTER_SET(TakeRecorderRelevancy_SpawnedActorKeys, SpawnedActorKeys.Num());
	TRACE_COUNTER_SET(TakeRecorderRelevancy_SpawnedActorKeysMemory, SpawnedActorKeys.GetAllocatedSize());
}

void FTakeRecorderWorldActorsRelevancyMonitor::HandleActorPreSpawn(AActor* InActor)
{
	if (!::IsValid(InActor) || !ClassEvaluator.IsClassPermitted(InActor->GetClass()))
	{
		return;
	}

	const FObjectKey ActorKey(InActor);
	PendingSpawnKeys.Add(ActorKey);

	// With both flags every permitted actor is admitted, so whether it spawned only matters when one flag is set.
	if (CandidateFlags != (ETakeRecorderRelevancyCandidateFlags::Spawned | ETakeRecorderRelevancyCandidateFlags::Existing))
	{
		SpawnedActorKeys.Add(ActorKey);
	}
}

void FTakeRecorderWorldActorsRelevancyMonitor::HandleActorRegistered(AActor* InActor)
{
	UE_SCOPED_TAKESOURCES_TRACE(FTakeRecorderWorldActorsRelevancyMonitor::HandleActorRegistered);
	UE_LOGF(LogTakesCore, VeryVerbose, "Relevancy monitor: actor registered: %ls", *GetNameSafe(InActor));

	// A spawning actor registers its components before its construction scripts run and its final transform is applied.
	if (!::IsValid(InActor))
	{
		return;
	}

	const FObjectKey ActorKey(InActor);
	if (!PendingSpawnKeys.Contains(ActorKey) && ClassEvaluator.IsClassPermitted(InActor->GetClass()) && IsAdmittedByFlags(ActorKey))
	{
		AddCandidate(*InActor);
	}
}

void FTakeRecorderWorldActorsRelevancyMonitor::HandleActorSpawned(AActor* InActor)
{
	UE_SCOPED_TAKESOURCES_TRACE(FTakeRecorderWorldActorsRelevancyMonitor::HandleActorSpawned);
	// Only spawns observed from their start count; any other actor is already a candidate or rejected by class. This relies on
	// the engine's default of broadcasting the spawn once FinishSpawning has run, so the actor arrives fully constructed. With
	// s.DelayOnActorSpawnedUntilFinishedSpawning off the broadcast comes early and a deferred spawn is evaluated before its
	// construction scripts and final transform, which is accepted rather than worked around: the alternatives admit a deferred
	// spawn even earlier, as components register before FinishSpawning whenever the actor has a native scene root.
	const FObjectKey ActorKey(InActor);
	if (PendingSpawnKeys.Remove(ActorKey) && ::IsValid(InActor) && IsAdmittedByFlags(ActorKey))
	{
		AddCandidate(*InActor);
	}
}

void FTakeRecorderWorldActorsRelevancyMonitor::HandleActorUnregistered(AActor* InActor)
{
	UE_SCOPED_TAKESOURCES_TRACE(FTakeRecorderWorldActorsRelevancyMonitor::HandleActorUnregistered);
	UE_LOGF(LogTakesCore, VeryVerbose, "Relevancy monitor: actor unregistered: %ls", *GetNameSafe(InActor));

	if (!InActor)
	{
		return;
	}

	const ETakeRecorderRelevancyRemoval Reason = InActor->IsActorBeingDestroyed() ? ETakeRecorderRelevancyRemoval::Destroyed : ETakeRecorderRelevancyRemoval::Unregistered;
	RemoveCandidate(FObjectKey(InActor), Reason);
}

void FTakeRecorderWorldActorsRelevancyMonitor::HandleActorDestroyed(AActor* InActor)
{
	UE_SCOPED_TAKESOURCES_TRACE(FTakeRecorderWorldActorsRelevancyMonitor::HandleActorDestroyed);
	const FObjectKey ActorKey(InActor);
	PendingSpawnKeys.Remove(ActorKey);
	SpawnedActorKeys.Remove(ActorKey);
	RemoveCandidate(ActorKey, ETakeRecorderRelevancyRemoval::Destroyed);
}

bool FTakeRecorderWorldActorsRelevancyMonitor::IsAdmittedByFlags(FObjectKey InActorKey) const
{
	if (EnumHasAllFlags(CandidateFlags, ETakeRecorderRelevancyCandidateFlags::Spawned | ETakeRecorderRelevancyCandidateFlags::Existing))
	{
		return true;
	}

	const ETakeRecorderRelevancyCandidateFlags ActorFlag = SpawnedActorKeys.Contains(InActorKey)
		? ETakeRecorderRelevancyCandidateFlags::Spawned
		: ETakeRecorderRelevancyCandidateFlags::Existing;
	return EnumHasAnyFlags(CandidateFlags, ActorFlag);
}

#if UE_ENABLE_DEBUG_DRAWING

void FTakeRecorderWorldActorsRelevancyMonitor::OnDebugDrawRelevantActors(UCanvas* InCanvas, APlayerController* InPlayerController)
{
	UE_SCOPED_TAKESOURCES_TRACE(FTakeRecorderWorldActorsRelevancyMonitor::OnDebugDrawRelevantActors);

	UWorld* ActiveWorld = GetMonitoredWorld().Get();
	if (!ActiveWorld)
	{
		return;
	}

	constexpr float BoxThickness = 2.0f;
	ForEachRelevantCandidate([ActiveWorld](UObject& InCandidate)
		{
			if (const TOptional<FBox> Bounds = Private::GetWorldBounds(&InCandidate))
			{
				DrawDebugBox(ActiveWorld, Bounds->GetCenter(), Bounds->GetExtent(), Private::DebugRelevantColor, false, -1.0f, 0, BoxThickness);
			}
		});
}

#endif // UE_ENABLE_DEBUG_DRAWING

void FTakeRecorderWorldActorsRelevancyMonitor::FClassEvaluator::Reset(const FClassFilter& InClassFilter)
{
	ClassFilter.IncludeActorClasses = Private::WithoutNullClasses(InClassFilter.IncludeActorClasses);
	ClassFilter.ExcludeActorClasses = Private::WithoutNullClasses(InClassFilter.ExcludeActorClasses);
	ClassFilter.EmptyIncludeBehavior = InClassFilter.EmptyIncludeBehavior;
	PermittedClassCache.Reset();
}

bool FTakeRecorderWorldActorsRelevancyMonitor::FClassEvaluator::IsClassPermitted(const UClass* InClass)
{
	if (!::IsValid(InClass))
	{
		return false;
	}

	const FObjectKey ClassKey(InClass);
	if (const bool* bCachedResult = PermittedClassCache.Find(ClassKey))
	{
		return *bCachedResult;
	}

	// Rule set actors decide relevancy, so they are never candidates themselves.
	const bool bIsExcluded = InClass->IsChildOf<ATakeRecorderRelevancyRuleSetActor>() || Private::ClassIsChildOfClassSet(*InClass, ClassFilter.ExcludeActorClasses);
	const bool bIsIncluded = ClassFilter.IncludeActorClasses.IsEmpty() ? ClassFilter.EmptyIncludeBehavior == ETakeRecorderRelevantActorEmptyIncludeBehavior::RecordEverything : Private::ClassIsChildOfClassSet(*InClass, ClassFilter.IncludeActorClasses);
	const bool bIsPermitted = !bIsExcluded && bIsIncluded;

	PermittedClassCache.Add(ClassKey, bIsPermitted);
	return bIsPermitted;
}

void FTakeRecorderWorldActorsRelevancyMonitor::FClassEvaluator::ForEachPermittedActor(UWorld& InWorld, TFunctionRef<void(AActor*)> InFunc)
{
	// Each iterator walks only actors of its class and subclasses.
	auto ForEachPermittedActorOfClass = [this, &InWorld, InFunc](const TSubclassOf<AActor>& InClass)
		{
			for (TActorIterator<AActor> It(&InWorld, InClass); It; ++It)
			{
				AActor* Actor = *It;
				if (IsClassPermitted(Actor->GetClass()))
				{
					InFunc(Actor);
				}
			}
		};

	if (ClassFilter.IncludeActorClasses.IsEmpty())
	{
		if (ClassFilter.EmptyIncludeBehavior == ETakeRecorderRelevantActorEmptyIncludeBehavior::RecordEverything)
		{
			ForEachPermittedActorOfClass(AActor::StaticClass());
		}
	}
	else
	{
		for (const TSubclassOf<AActor>& IncludeClass : ClassFilter.IncludeActorClasses)
		{
			ForEachPermittedActorOfClass(IncludeClass);
		}
	}
}

} // namespace UE::TakesCore
