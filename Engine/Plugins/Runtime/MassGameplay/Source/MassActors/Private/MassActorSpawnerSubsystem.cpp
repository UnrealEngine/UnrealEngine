// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassActorSpawnerSubsystem.h"

#include "Algo/Heapify.h"
#include "Algo/HeapPop.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "MassActorPoolableInterface.h"
#include "MassActorTypes.h"
#include "MassAgentComponent.h"
#include "MassEntitySubsystem.h"
#include "MassSimulationSettings.h"
#include "MassSimulationSubsystem.h"
#include "MassSpawner.h"
#include "MassSpawnerInternalTypes.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "VisualLogger/VisualLogger.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassActorSpawnerSubsystem)

CSV_DEFINE_CATEGORY(MassActors, true);

namespace UE::Mass::Actors
{
	bool bUseActorPooling = true;
	bool bUseGUIDToNameActors = false;
	namespace
	{
		FAutoConsoleVariableRef CVars[] = 
		{
			{TEXT("ai.mass.actorpooling"), bUseActorPooling, TEXT("Use Actor Pooling. DEPRECATED. uSE "), ECVF_Scalability}
			, {TEXT("mass.spawning.actorpooling"), bUseActorPooling, TEXT("Use Actor Pooling"), ECVF_Scalability}
			, {TEXT("mass.spawning.UseGUIDToNameActors"), bUseGUIDToNameActors, TEXT("Whether to include spawn request's GUID in the spawned actor's name. Using this can result in some actors being reused if their name matches")}
		};
	}
	
}

//----------------------------------------------------------------------//
// UMassActorSpawnerSubsystem 
//----------------------------------------------------------------------//
void UMassActorSpawnerSubsystem::RetryActorSpawnRequest(const FMassActorSpawnRequestHandle SpawnRequestHandle)
{
	check(SpawnRequestHandleManager.IsValidHandle(SpawnRequestHandle));
	const int32 Index = SpawnRequestHandle.GetIndex();
	check(SpawnRequests.IsValidIndex(Index));
	FMassActorSpawnRequest& SpawnRequest = SpawnRequests[SpawnRequestHandle.GetIndex()].GetMutable<FMassActorSpawnRequest>();
	if (ensureMsgf(SpawnRequest.SpawnStatus == ESpawnRequestStatus::Failed, TEXT("Can only retry failed spawn requests")))
	{
		UWorld* World = GetWorld();
		check(World);

		SpawnRequest.SpawnStatus = ESpawnRequestStatus::RetryPending;
		SpawnRequest.SerialNumber = RequestSerialNumberCounter.fetch_add(1);
		SpawnRequest.RequestedTime = World->GetTimeSeconds();
	}
}

bool UMassActorSpawnerSubsystem::RemoveActorSpawnRequest(FMassActorSpawnRequestHandle& SpawnRequestHandle)
{
	if (!ensureMsgf(SpawnRequestHandleManager.RemoveHandle(SpawnRequestHandle), TEXT("Invalid spawn request handle")))
	{
		return false;
	}

	check(SpawnRequests.IsValidIndex(SpawnRequestHandle.GetIndex()));
	FMassActorSpawnRequest& SpawnRequest = SpawnRequests[SpawnRequestHandle.GetIndex()].GetMutable<FMassActorSpawnRequest>();
	check(SpawnRequest.SpawnStatus != ESpawnRequestStatus::Processing);
	SpawnRequestHandle.Invalidate();
	SpawnRequest.Reset();
	return true;
}

void UMassActorSpawnerSubsystem::ConditionalDestroyActor(UWorld& World, AActor& ActorToDestroy)
{
	UWorld* ActorsWorld = ActorToDestroy.GetWorld();

	// we directly call DestroyActors only if they're tied to the current world.
	// Otherwise we rely on engine mechanics to get rid of them.
	bool bDestroyed = false;
	if (ActorsWorld == &World)
	{
		// note that DestroyActor can refuse, e.g. for networked actors that the local instance has no authority over
		bDestroyed = World.DestroyActor(&ActorToDestroy);
	}
	else
	{
		ensureMsgf(ActorToDestroy.HasActorBegunPlay() == false, TEXT("Failed to destroy %s due to world mismatch, while the actor is still being valid (as indicated by HasActorBegunPlay() == true)")
			, *ActorToDestroy.GetName());
	}

	if (bDestroyed == false)
	{
		// The actor remains alive and this subsystem no longer tracks it - relinquish the dormancy suppression
		// so the agent component can register again wherever the actor ends up.
		if (UMassAgentComponent* AgentComp = ActorToDestroy.FindComponentByClass<UMassAgentComponent>())
		{
			AgentComp->SetRegistrationPaused(false);
		}
	}
}

void UMassActorSpawnerSubsystem::DestroyActor(AActor* Actor, bool bImmediate /*= false*/)
{
	check(Actor);

	// We need to unregister immediately MassAgentComponent as it will become out of sync with mass
	if (UMassAgentComponent* AgentComp = Actor->FindComponentByClass<UMassAgentComponent>())
	{
		// All we want here it to unregister with the subsysem, not unregister the component as we want to keep it for futher usage if we put the actor in the pool.
		AgentComp->UnregisterWithAgentSubsystem();
		// The actor is dormant from now on (queued for destruction or heading to the pool). Suppress agent subsystem
		// registration so that incidental component registration cycling can't re-register it as a regular agent.
		// Registration gets resumed when the actor is fetched from the pool.
		AgentComp->SetRegistrationPaused(true);
	}

	if(bImmediate)
	{
		if (!ReleaseActorToPool(Actor))
		{
			// Couldn't release actor back to pool, so destroy it
			UWorld* World = GetWorld();
			check(World);
			ConditionalDestroyActor(*World, *Actor);

			--NumActorSpawned;
		}
	}
	else
	{
		ActorsToDestroy.Add(Actor);
	}
}

bool UMassActorSpawnerSubsystem::ReleaseActorToPool(AActor* Actor)
{
	if (!IsActorPoolingEnabled())
	{
		return false;
	}

	const bool bIsPoolableActor = Actor->Implements<UMassActorPoolableInterface>();
	if (bIsPoolableActor && IMassActorPoolableInterface::Execute_CanBePooled(Actor))
	{
		UMassAgentComponent* AgentComp = Actor->FindComponentByClass<UMassAgentComponent>();
		if (!AgentComp || AgentComp->IsReadyForPooling())
		{
			if (AgentComp)
			{
				AgentComp->UnregisterWithAgentSubsystem();
				// see the matching call in DestroyActor - callers can release to pool without going through
				// DestroyActor, so ensure the pooled actor's component won't re-register while dormant
				// (pausing has to follow the unregistration - it's only allowed for unregistered components).
				AgentComp->SetRegistrationPaused(true);
			}
			// deliberately run after the agent component got its registration paused: PrepareForPooling is
			// blueprint-implementable, so it can indirectly cycle component registration, and with registration
			// not paused yet that would re-register the component with the agent subsystem, defeating the dormancy
			IMassActorPoolableInterface::Execute_PrepareForPooling(Actor);
			Actor->SetActorHiddenInGame(true);

			auto& Pool = PooledActors.FindOrAdd(Actor->GetClass());
			checkf(Pool.Find(Actor) == INDEX_NONE, TEXT("Actor%s is already in the pool"), *AActor::GetDebugName(Actor));
			Pool.Add(Actor);
			++NumActorPooled;
			return true;
		}
	}
	return false;
}

FMassActorSpawnRequestHandle UMassActorSpawnerSubsystem::RequestActorSpawnInternal(const FConstStructView SpawnRequestView)
{
	// The handle manager has a freelist of the release indexes, so it can return us a index that we previously used.
	const FMassActorSpawnRequestHandle SpawnRequestHandle = SpawnRequestHandleManager.GetNextHandle();
	const int32 Index = SpawnRequestHandle.GetIndex();

	// Check if we need to grow the array, otherwise it is a previously released index that was returned.
	if (!SpawnRequests.IsValidIndex(Index))
	{
		checkf(SpawnRequests.Num() == Index, TEXT("This case should only be when we need to grow the array of one element."));
		SpawnRequests.Emplace(SpawnRequestView);
	}
	else
	{
		SpawnRequests[Index] = SpawnRequestView;
	}

	UWorld* World = GetWorld();
	check(World);

	// Initialize the spawn request status
	FMassActorSpawnRequest& SpawnRequest = GetMutableSpawnRequest<FMassActorSpawnRequest>(SpawnRequestHandle);
	SpawnRequest.SpawnStatus = ESpawnRequestStatus::Pending;
	SpawnRequest.SerialNumber = RequestSerialNumberCounter.fetch_add(1);
	SpawnRequest.RequestedTime = World->GetTimeSeconds();

	return SpawnRequestHandle;
}

void UMassActorSpawnerSubsystem::BuildSpawnCandidateList(TConstArrayView<FMassActorSpawnRequestHandle> InHandles
	, TConstArrayView<FInstancedStruct> InSpawnRequests, TArray<FSpawnRequestCandidate>& OutCandidates)
{
	OutCandidates.Reserve(OutCandidates.Num() + InHandles.Num());

	for (const FMassActorSpawnRequestHandle& Handle : InHandles)
	{
		if (!Handle.IsValid() || !InSpawnRequests.IsValidIndex(Handle.GetIndex()))
		{
			continue;
		}
		const FMassActorSpawnRequest* SpawnRequest = InSpawnRequests[Handle.GetIndex()].GetPtr<FMassActorSpawnRequest>();
		if (SpawnRequest == nullptr)
		{
			continue;
		}
		if (SpawnRequest->SpawnStatus == ESpawnRequestStatus::Pending)
		{
			// A NaN priority would break FSpawnRequestCandidate's strict weak ordering; demote it to least-important
			const float Priority = FMath::IsNaN(SpawnRequest->Priority) ? MAX_FLT : SpawnRequest->Priority;
			OutCandidates.Add({.Handle = Handle, .Priority = Priority, .RequestSerialNumber = SpawnRequest->SerialNumber});
		}
		else if (SpawnRequest->SpawnStatus == ESpawnRequestStatus::RetryPending)
		{
			// No priority on retries just FIFO
			OutCandidates.Add({.Handle = Handle, .RequestSerialNumber = SpawnRequest->SerialNumber, .Tier = ESpawnCandidateTier::RetryPending});
		}
	}
}

void UMassActorSpawnerSubsystem::SelectRequestsToSpawn(TArray<FSpawnRequestCandidate>& OutCandidates) const
{
	BuildSpawnCandidateList(SpawnRequestHandleManager.GetHandles(), SpawnRequests, OutCandidates);
}

ESpawnRequestStatus UMassActorSpawnerSubsystem::SpawnOrRetrieveFromPool(const FSpawnArgs& Args)
{
	if (IsActorPoolingEnabled())
	{
		auto* Pool = PooledActors.Find(Args.Request.Template);

		if (Pool && Pool->Num() > 0)
		{
			AActor* PooledActor = nullptr;
			do
			{
				PooledActor = Pool->Pop(EAllowShrinking::No);
				--NumActorPooled;
			} while (IsValid(PooledActor) == false && Pool->Num() > 0);

			if (IsValid(PooledActor))
			{
				PooledActor->SetActorHiddenInGame(false);
				PooledActor->SetActorTransform(Args.Request.Transform, false, nullptr, ETeleportType::ResetPhysics);

				IMassActorPoolableInterface::Execute_PrepareForGame(PooledActor);

				if (UMassAgentComponent* AgentComp = PooledActor->FindComponentByClass<UMassAgentComponent>())
				{
					// the actor is coming out of dormancy - registration was suspended when it entered the pool
					AgentComp->SetRegistrationPaused(false);
					// normally this function gets called from UMassAgentComponent::OnRegister. We need to call it manually here
					// since we're bringing this actor our of a pool.
					AgentComp->RegisterWithAgentSubsystem();
				}

				Args.Request.SpawnedActor = PooledActor;
				return ESpawnRequestStatus::Succeeded;
			}
		}
	}

	FActorSpawnParameters ActorSpawnParameters;
	ESpawnRequestStatus SpawnStatus = SpawnActor(Args, ActorSpawnParameters);

	if (SpawnStatus == ESpawnRequestStatus::Succeeded)
	{
		if (IsValidChecked(Args.Request.SpawnedActor))
		{
			++NumActorSpawned;
		}
	}
	else
	{
		UE_VLOG_CAPSULE(this, LogMassActor, Error,
					Args.Request.Transform.GetLocation(),
					Args.Request.Template.GetDefaultObject()->GetSimpleCollisionHalfHeight(),
					Args.Request.Template.GetDefaultObject()->GetSimpleCollisionRadius(),
					Args.Request.Transform.GetRotation(),
					FColor::Red,
					TEXT("Unable to spawn actor for Mass entity [%s]"), *Args.Request.MassAgent.DebugGetDescription());
	}

	return SpawnStatus;
}

TObjectPtr<AActor> UMassActorSpawnerSubsystem::FindActorByName(const FName ActorName, ULevel* OverrideLevel) const
{
	TObjectPtr<AActor> FoundActor;
	check(GetWorld());
	OverrideLevel = OverrideLevel ? OverrideLevel : GetWorld()->GetCurrentLevel();
	
	if (UObject* FoundObject = StaticFindObjectFast(nullptr, OverrideLevel, ActorName))
	{
		FoundActor = Cast<AActor>(FoundObject);
		if (FoundObject)
		{
			if (IsValid(FoundActor) == false)
			{
				FoundActor->ClearGarbage();
			}
		}
	}
	return FoundActor;
}

ESpawnRequestStatus UMassActorSpawnerSubsystem::SpawnActor(const FSpawnArgs& Args, FActorSpawnParameters& InOutSpawnParameters) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UMassActorSpawnerSubsystem::SpawnActor);

	if (UE::Mass::Actors::bUseGUIDToNameActors && Args.Request.Guid.IsValid())
	{
		// offsetting `D` by 1 since `0` has special meaning for FNames
		InOutSpawnParameters.Name = FName(FString::Printf(TEXT("%s_%ud_%ud_%ud"), *Args.Request.Template->GetName(), Args.Request.Guid.A, Args.Request.Guid.B, Args.Request.Guid.C), Args.Request.Guid.D + 1);
		//InOutSpawnParameters.OverrideLevel = InOutSpawnParameters.OverrideLevel ? OverrideLevel : World->GetCurrentLevel();

		Args.Request.SpawnedActor = FindActorByName(InOutSpawnParameters.Name, InOutSpawnParameters.OverrideLevel ? InOutSpawnParameters.OverrideLevel : Args.World->GetCurrentLevel());
		if (Args.Request.SpawnedActor)
		{
			Args.Request.SpawnedActor->SetActorEnableCollision(true);
			Args.Request.SpawnedActor->SetActorHiddenInGame(false);
			return ESpawnRequestStatus::Succeeded;
		}
	}

	InOutSpawnParameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	Args.Request.SpawnedActor = Args.World->SpawnActor<AActor>(Args.Request.Template, Args.Request.Transform, InOutSpawnParameters);
	if (IsValid(Args.Request.SpawnedActor))
	{
#if WITH_EDITOR
		const FMassCreatedBySpawner* CreatedBy = Args.EntityManager.GetFragmentDataPtr<FMassCreatedBySpawner>(Args.Request.MassAgent);
		if (CreatedBy && CreatedBy->Spawner)
		{
			const FString& FolderName = CreatedBy->Spawner->GetActorLabel();
			Args.Request.SpawnedActor->SetFolderPath(FName(FolderName));
		}
#endif
		return ESpawnRequestStatus::Succeeded;
	}
	else
	{
		// World->SpawnActor can hand back a non-null but pending-kill actor (e.g. construction script
		// destroyed it, or world is tearing down). Callers - and the assert at MassRepresentationSubsystem
		// case ESpawnRequestStatus::Failed - require the invariant: Failed implies SpawnedActor==nullptr.
		Args.Request.SpawnedActor = nullptr;
		return ESpawnRequestStatus::Failed;
	}
}

void UMassActorSpawnerSubsystem::ProcessPendingSpawningRequest(const double MaxTimeSlicePerTick)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UMassActorSpawnerSubsystem::ProcessPendingSpawningRequest);

	SpawnRequestHandleManager.ShrinkHandles();

	if (SpawnRequestHandleManager.CalcNumUsedHandles() == 0)
	{
		// Nothing in flight - also release the scratch buffer instead of retaining last tick's capacity and
		// stale candidates
		SpawnCandidates.Empty();
		return;
	}

	// A non-positive budget disables spawning for the tick, matching the old implementation where the time slice
	// check preceded the first iteration. Like the idle path above, don't retain stale candidates across
	// disabled ticks.
	if (MaxTimeSlicePerTick <= 0.0)
	{
		SpawnCandidates.Empty();
		return;
	}

	// Selection cost counts against the time slice, same as the per-request scan used to
	const double TimeSliceEnd = FPlatformTime::Seconds() + MaxTimeSlicePerTick;

	// Moving the scratch buffer to a local keeps the loop safe against re-entrant calls (delegates fired below can
	// run arbitrary code) - a nested call finds an empty member and operates on its own array. Moving it back at
	// the end preserves the allocation across ticks.
	TArray<FSpawnRequestCandidate> Candidates = MoveTemp(SpawnCandidates);
	Candidates.Reset();

	{
		TRACE_CPUPROFILER_EVENT_SCOPE(UMassActorSpawnerSubsystem::SelectRequestsToSpawn);
		SelectRequestsToSpawn(Candidates);
		// Heap-ordering is owned here rather than required of SelectRequestsToSpawn overrides, which can return
		// candidates in any order. Heapify instead of a full sort: only as many candidates get popped as the time
		// slice allows, so O(N + ConsumedCount * log N) beats O(N * log N).
		Algo::Heapify(Candidates);
	}

	if (Candidates.Num() > 0)
	{
		TNotNull<UWorld*> World = GetWorld();
		FMassEntityManager& EntityManager = World->GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();

		// The AttemptIndex == 0 test guarantees the top candidate always gets popped and attempted even if the
		// selection pass consumed the whole slice. Note the guarantee is one attempt, not one spawn - a top
		// candidate that fails revalidation still counts.
		for (int32 AttemptIndex = 0; Candidates.Num() > 0 && (AttemptIndex == 0 || FPlatformTime::Seconds() < TimeSliceEnd); ++AttemptIndex)
		{
			Algo::HeapPop(Candidates);
			FSpawnRequestCandidate Candidate = Candidates.Pop(EAllowShrinking::No);
			const FMassActorSpawnRequestHandle SpawnRequestHandle = Candidate.Handle;

			// Delegates fired while processing earlier candidates can remove or mutate any request, so every candidate
			// gets revalidated before being processed. The first candidate is consumed before anything had a chance to
			// invalidate it though, so it failing these checks means the selection itself picked an ineligible request.
			if (!SpawnRequestHandle.IsValid() || !SpawnRequestHandleManager.IsValidHandle(SpawnRequestHandle))
			{
				ensureMsgf(AttemptIndex > 0, TEXT("The top spawn candidate is invalid before anything was processed - selection produced an ineligible candidate"));
				continue;
			}

			FStructView SpawnRequestView = SpawnRequests[SpawnRequestHandle.GetIndex()];

			FSpawnArgs Args =
			{
				.World         = World,
				.EntityManager = EntityManager,
				.RequestHandle = SpawnRequestHandle,
				.RequestView   = SpawnRequestView,
				.Request       = SpawnRequestView.Get<FMassActorSpawnRequest>(),
			};

			if (Args.Request.SpawnStatus != ESpawnRequestStatus::Pending && Args.Request.SpawnStatus != ESpawnRequestStatus::RetryPending)
			{
				ensureMsgf(AttemptIndex > 0, TEXT("The top spawn candidate's request is not pending before anything was processed - selection produced an already-processed candidate"));
				continue;
			}

			ESpawnRequestStatus Result = ProcessSpawnRequestImpl(Args);
			ensureMsgf(Result != ESpawnRequestStatus::None
				, TEXT("Getting ESpawnRequestStatus::None as a result in this context is unexpected. Needs to be investigated."));
		}
	}

	SpawnCandidates = MoveTemp(Candidates);
}

ESpawnRequestStatus UMassActorSpawnerSubsystem::ProcessSpawnRequest(const FMassActorSpawnRequestHandle SpawnRequestHandle)
{
	if (!SpawnRequestHandle.IsValid()
		|| !SpawnRequestHandleManager.IsValidHandle(SpawnRequestHandle))
	{
		return ESpawnRequestStatus::None;
	}

	FStructView SpawnRequestView = SpawnRequests[SpawnRequestHandle.GetIndex()];
	FMassActorSpawnRequest& SpawnRequest = SpawnRequestView.Get<FMassActorSpawnRequest>();

	return ProcessSpawnRequest(SpawnRequestHandle, SpawnRequestView, SpawnRequest);
}

ESpawnRequestStatus UMassActorSpawnerSubsystem::ProcessSpawnRequest(const FMassActorSpawnRequestHandle SpawnRequestHandle, FStructView SpawnRequestView, FMassActorSpawnRequest& SpawnRequest)
{
	UWorld* World = GetWorld();
	FSpawnArgs Args =
	{
		.World         = World,
		.EntityManager = World->GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager(),
		.RequestHandle = SpawnRequestHandle,
		.RequestView   = SpawnRequestView,
		.Request       = SpawnRequest,
	};
	return ProcessSpawnRequestImpl(Args);
}

ESpawnRequestStatus UMassActorSpawnerSubsystem::ProcessSpawnRequestImpl(const FSpawnArgs& Args)
{
	if (!ensureMsgf(Args.Request.IsFinished() == false, TEXT("Finished spawn requests are not expected to be processed again. Bailing out.")))
	{
		// returning None rather than the actual SpawnRequest.SpawnStatus to indicate the issue has occurred. 
		return ESpawnRequestStatus::None;
	}

	// Do the spawning
	Args.Request.SpawnStatus = ESpawnRequestStatus::Processing;

	// Call the pre spawn delegate on the spawn request
	if (Args.Request.ActorPreSpawnDelegate.IsBound())
	{
		Args.Request.ActorPreSpawnDelegate.Execute(Args.RequestHandle, Args.RequestView);
	}

	Args.Request.SpawnStatus = SpawnOrRetrieveFromPool(Args);

	if (Args.Request.IsFinished())
	{
		if (Args.Request.SpawnStatus == ESpawnRequestStatus::Succeeded && IsValid(Args.Request.SpawnedActor))
		{
			// bUseGUIDToNameActors enables name-based actor reuse: SpawnActor derives the actor's name from the
			// spawn request's GUID and, if an actor of that name already exists, revives it instead of spawning
			// a new one. Such a revived actor can still be tracked by this subsystem - sitting in the destruction
			// queues, or in the actor pool (possible when actor pooling gets disabled via mass.spawning.actorpooling
			// while actors are already pooled) - so it has to be removed from those. No other spawn path needs this
			// cleanup: pool retrieval removes the actor from the pool as it hands it out, and a plain SpawnActor
			// returns a brand new object.
			if (UE::Mass::Actors::bUseGUIDToNameActors)
			{
				// remove so a later ProcessPendingDestruction doesn't pool or destroy the actor that's now live again
				ActorsToDestroy.RemoveSingleSwap(Args.Request.SpawnedActor, EAllowShrinking::No);
				DeactivatedActorsToDestroy.RemoveSingleSwap(Args.Request.SpawnedActor, EAllowShrinking::No);
				// remove so a later pool retrieval doesn't hand the very same actor over to a different entity
				if (auto* Pool = PooledActors.Find(Args.Request.SpawnedActor->GetClass()))
				{
					if (Pool->RemoveSingleSwap(Args.Request.SpawnedActor, EAllowShrinking::No) > 0)
					{
						--NumActorPooled;
					}
				}
			}

			if (UMassAgentComponent* AgentComp = Args.Request.SpawnedActor->FindComponentByClass<UMassAgentComponent>())
			{
				if (AgentComp->IsEntityPendingCreation() == false && AgentComp->IsPuppet() == false
					&& AgentComp->IsPuppetReplicationPending() == false && AgentComp->IsNetSimulating() == false)
				{
					// SetPuppetHandle requires the component to be in the EntityPendingCreation state. The component can
					// end up elsewhere: component registration cycling (e.g. editor-triggered global component
					// re-registration) while the actor sat in the pool re-registers it as a regular agent, and the next
					// PrePhysics phase creates a full entity for it (EntityCreated); or the component never registered
					// at all (None). Reset it back to a clean registration - unregistering destroys the stray entity
					// if one was created.
					UE_VLOG_UELOGF(this, LogMassActor, Warning
						, "%hs: %ls's agent component expected to be in EntityPendingCreation state but is in %ls (entity handle %ls). Re-registering the component."
						, __FUNCTION__, *GetNameSafe(Args.Request.SpawnedActor), *UEnum::GetValueAsString(AgentComp->GetState())
						, *AgentComp->GetEntityHandle().DebugGetDescription());

					AgentComp->UnregisterWithAgentSubsystem();
					// the component could still be marked dormant if the actor got fished out of the destruction
					// queue (e.g. via name-based actor reuse) rather than the pool - resume before re-registering
					AgentComp->SetRegistrationPaused(false);
					AgentComp->RegisterWithAgentSubsystem();
				}

				if (AgentComp->IsEntityPendingCreation())
				{
					AgentComp->SetPuppetHandle(Args.Request.MassAgent);
				}
				else if (AgentComp->IsNetSimulating())
				{
					// net-simulating components (including those pending puppet replication) don't get bound here -
					// their entity association is driven by replication: either NetID arrival (OnRep_NetID ->
					// UMassAgentSubsystem::NotifyMassAgentComponentReplicated) or the replicated entity showing up
					// (UMassAgentSubsystem::OnMassAgentAddedToReplication). Skipping SetPuppetHandle is the expected
					// client-side behavior, not a failure.
					UE_VLOG_UELOGF(this, LogMassActor, Verbose
						, "%hs: skipping SetPuppetHandle for %ls's net-simulating agent component (state %ls) - entity binding is driven by replication"
						, __FUNCTION__, *GetNameSafe(Args.Request.SpawnedActor), *UEnum::GetValueAsString(AgentComp->GetState()));
				}
				else if (AgentComp->GetEntityHandle() != Args.Request.MassAgent)
				{
					// the re-registration above failed or the component is bound to a different entity - calling
					// SetPuppetHandle in either case would trip its EntityPendingCreation-only state check. The
					// request still completes, but the spawned actor remains bound to whatever entity it already
					// represents rather than Args.Request.MassAgent, so make the skip loud - an unbound entity is
					// a simulation-integrity problem, not a curiosity.
					ensureMsgf(false
						, TEXT("%hs: failed to make %s's agent component a puppet of entity %s - component is in state %s while EntityPendingCreation is required")
						, __FUNCTION__, *GetNameSafe(Args.Request.SpawnedActor), *Args.Request.MassAgent.DebugGetDescription()
						, *UEnum::GetValueAsString(AgentComp->GetState()));
					UE_VLOG_UELOGF(this, LogMassActor, Error
						, "%hs: failed to make %ls's agent component a puppet of entity %ls - component is in state %ls while EntityPendingCreation is required"
						, __FUNCTION__, *GetNameSafe(Args.Request.SpawnedActor), *Args.Request.MassAgent.DebugGetDescription()
						, *UEnum::GetValueAsString(AgentComp->GetState()));
				}
				// else: the component is already bound to the very entity this request represents - nothing to do
			}
		}

		EMassActorSpawnRequestAction PostAction = EMassActorSpawnRequestAction::Remove;

		// Call the post spawn delegate on the spawn request
		if (Args.Request.ActorPostSpawnDelegate.IsBound())
		{
			PostAction = Args.Request.ActorPostSpawnDelegate.Execute(Args.RequestHandle, Args.RequestView);
		}

		if (PostAction == EMassActorSpawnRequestAction::Remove)
		{
			// If notified, remove the spawning request
			ensureMsgf(SpawnRequestHandleManager.RemoveHandle(Args.RequestHandle), TEXT("When providing a delegate, the spawn request gets automatically removed, no need to remove it on your side"));
		}
	}
	else
	{
		// lower priority
		Args.Request.SpawnStatus = ESpawnRequestStatus::RetryPending;
	}

	return Args.Request.SpawnStatus;
}

void UMassActorSpawnerSubsystem::ProcessPendingDestruction(const double MaxTimeSlicePerTick)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UMassActorSpawnerSubsystem::ProcessPendingDestruction);

	UWorld* World = GetWorld();
	check(World);

	const ENetMode CurrentWorldNetMode = World->GetNetMode();
	const bool bHasToDestroyAllActorsOnServerSide = CurrentWorldNetMode != NM_Client && CurrentWorldNetMode != NM_Standalone;
	const double TimeSliceEnd = FPlatformTime::Seconds() + MaxTimeSlicePerTick;

	{
		// Try release to pool actors or destroy them
		TRACE_CPUPROFILER_EVENT_SCOPE(DestroyActors);
		while ((DeactivatedActorsToDestroy.Num() || ActorsToDestroy.Num()) && 
			   (bHasToDestroyAllActorsOnServerSide || FPlatformTime::Seconds() <= TimeSliceEnd))
		{
			AActor* ActorToDestroy = DeactivatedActorsToDestroy.Num() ? DeactivatedActorsToDestroy.Pop(EAllowShrinking::No) : ActorsToDestroy.Pop(EAllowShrinking::No);
			if (ActorToDestroy && !ReleaseActorToPool(ActorToDestroy))
			{
				// Couldn't release actor back to pool, so destroy it
				ConditionalDestroyActor(*World, *ActorToDestroy);
				--NumActorSpawned;
			}
		}
	}

	if(ActorsToDestroy.Num())
	{
		// Try release to pool remaining actors or deactivate them
		TRACE_CPUPROFILER_EVENT_SCOPE(DeactivateActors);
		for (AActor* ActorToDestroy : ActorsToDestroy)
		{
			if (!ReleaseActorToPool(ActorToDestroy))
			{
				// Couldn't release actor back to pool, do simple deactivate instead
				ActorToDestroy->SetActorEnableCollision(false);
				ActorToDestroy->SetActorHiddenInGame(true);
				ActorToDestroy->SetActorTickEnabled(false);
				DeactivatedActorsToDestroy.Add(ActorToDestroy);
			}
		}
		ActorsToDestroy.Reset();
	}
}

void UMassActorSpawnerSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	UMassSimulationSubsystem* SimSystem = Collection.InitializeDependency<UMassSimulationSubsystem>();
	check(SimSystem);

	Super::Initialize(Collection);

	SimSystem->GetOnProcessingPhaseStarted(EMassProcessingPhase::PrePhysics).AddUObject(this, &UMassActorSpawnerSubsystem::OnPrePhysicsPhaseStarted);
	SimSystem->GetOnProcessingPhaseFinished(EMassProcessingPhase::PrePhysics).AddUObject(this, &UMassActorSpawnerSubsystem::OnPrePhysicsPhaseFinished);
}

void UMassActorSpawnerSubsystem::Deinitialize()
{
	Super::Deinitialize();

	if (const UWorld* World = GetWorld())
	{
		if (UMassSimulationSubsystem* SimSystem = UWorld::GetSubsystem<UMassSimulationSubsystem>(World))
		{
			SimSystem->GetOnProcessingPhaseStarted(EMassProcessingPhase::PrePhysics).RemoveAll(this);
			SimSystem->GetOnProcessingPhaseFinished(EMassProcessingPhase::PrePhysics).RemoveAll(this);
		}
	}
}

void UMassActorSpawnerSubsystem::OnPrePhysicsPhaseStarted(const float DeltaSeconds)
{
	// Spawn actors before processors run so they can operate on deterministic actor state for the frame
	// 
	// Note: MassRepresentationProcessor relies on actor spawns being processed before it runs so it can confirm the
	// spawn and clean up the previous representation  
	const UMassSimulationSettings* SimSettings = GetDefault<UMassSimulationSettings>();
	check(SimSettings);
	ProcessPendingSpawningRequest(SimSettings->DesiredActorSpawningTimeSlicePerTick);

	CSV_CUSTOM_STAT(MassActors, NumSpawned, NumActorSpawned, ECsvCustomStatOp::Accumulate);
	CSV_CUSTOM_STAT(MassActors, NumPooled, NumActorPooled, ECsvCustomStatOp::Accumulate);
}

void UMassActorSpawnerSubsystem::OnPrePhysicsPhaseFinished(const float DeltaSeconds)
{
	// Destroy any actors queued for destruction this frame and hide any we didn't get to within the max processing time
	// 
	// Note: MassRepresentationProcessor relies on actor destruction processing after it runs so it can clean up
	// unwanted actor representations that it has replaced for this frame. It also relies on this running before physics
	// so unwanted representations don't interfere with new physics enabled actors 
	const UMassSimulationSettings* SimSettings = GetDefault<UMassSimulationSettings>();
	check(SimSettings);
	ProcessPendingDestruction(SimSettings->DesiredActorDestructionTimeSlicePerTick);
}

void UMassActorSpawnerSubsystem::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	UMassActorSpawnerSubsystem* MASS = Cast<UMassActorSpawnerSubsystem>(InThis);
	if (MASS)
	{
		for (auto It = MASS->PooledActors.CreateIterator(); It; ++It)
		{
			Collector.AddReferencedObjects<AActor>(It.Value());
		}
	}

	Super::AddReferencedObjects(InThis, Collector);
}

void UMassActorSpawnerSubsystem::EnableActorPooling() 
{ 
	bActorPoolingEnabled = true; 
}

void UMassActorSpawnerSubsystem::DisableActorPooling() 
{
	bActorPoolingEnabled = false;

	ReleaseAllResources();

}

bool UMassActorSpawnerSubsystem::IsActorPoolingEnabled()
{
	return UE::Mass::Actors::bUseActorPooling && bActorPoolingEnabled;
}

void UMassActorSpawnerSubsystem::ReleaseAllResources()
{
	if (UWorld* World = GetWorld())
	{
		for (auto It = PooledActors.CreateIterator(); It; ++It)
		{
			auto& ActorArray = It.Value();
			for (int i = 0; i < ActorArray.Num(); i++)
			{
				if (ActorArray[i])
				{
					ConditionalDestroyActor(*World, *ActorArray[i]);
				}
			}
			NumActorSpawned -= ActorArray.Num();
		}
	}
	PooledActors.Empty();

	NumActorPooled = 0;
	CSV_CUSTOM_STAT(MassActors, NumSpawned, NumActorSpawned, ECsvCustomStatOp::Accumulate);
	CSV_CUSTOM_STAT(MassActors, NumPooled, NumActorPooled, ECsvCustomStatOp::Accumulate);
}
