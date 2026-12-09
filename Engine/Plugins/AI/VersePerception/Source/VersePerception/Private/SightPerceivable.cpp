// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SightPerceivable.h"

#include "ActorEntitySubsystem.h"
#include "AISystem.h"
#include "AutoRTFM.h"
#include "GameFramework/Actor.h"
#include "CollisionQueryParams.h"
#include "Component.h"
#include "Engine/World.h"
#include "Entity.h"
#include "SightPerceptionComponents.h"
#include "MeshEntityComponent.h"
#include "Physics/EntityComponentChaosData.h"
#include "PhysicsEngine/PhysicsObjectExternalInterface.h"
#include "Physics/VersePhysicsScene.h"
#include "Physics/VerseRigidBody.h"
#include "RigidBodyComponent.h"
#include "SightObserver.h"
#include "SightProxyRegistry.h"
#include "SimulationEntity.h"
#include "SpatialMath/Vector3.h"
#include "TransformEntityComponent.h"
#include "WorldCollision.h"

DEFINE_LOG_CATEGORY_STATIC(LogSightPerception, Log, All);

namespace
{
	/** Holds past this many consecutive queries stop being believed. */
	constexpr int32 MaxConsecutiveHolds = 8;

	/** Trace channel for line of sight, read from the setting the sense uses. */
	ECollisionChannel GetSightTraceChannel()
	{
		return GET_AI_CONFIG_VAR(DefaultSightCollisionChannel);
	}

	bool GUseAsyncTraces = true;
	FAutoConsoleVariableRef CVarUseAsyncTraces(
		TEXT("verse.Sight.UseAsyncTraces"),
		GUseAsyncTraces,
		TEXT("Whether Verse sight resolves line of sight with asynchronous traces. Disable to fall back to synchronous traces."));
}

void USightPerceivable::Initialize(verse::component* InEmitter)
{
	Emitter = InEmitter;
}

verse::component* USightPerceivable::GetEmitterComponent() const
{
	return Emitter.Get();
}

FVector USightPerceivable::GetPerceptionLocation() const
{
	if (verse::component* EmitterComp = Emitter.Get())
	{
		if (verse::entity* EmitterEntity = EmitterComp->GetEntity())
		{
			if (const verse::transform_component* Transform = verse::transform_component::GetNearestTransformComponent(EmitterEntity))
			{
				return Transform->GetGlobalFTransform().GetLocation();
			}
		}
	}
	return FAISystem::InvalidLocation;
}

FGenericTeamId USightPerceivable::GetPerceptionTeamId() const
{
	// NoTeam until verse team system is live
	return FGenericTeamId::NoTeam;
}

USightPerceivable::EPointsResult USightPerceivable::GatherVisibilityPositions(TArray<FVector>& OutPositions) const
{
	OutPositions.Reset();

	verse::sight_emitter_component* EmitterComp = Cast<verse::sight_emitter_component>(Emitter.Get());
	if (!EmitterComp)
	{
		return EPointsResult::NotEmitting;
	}

	// Backstop for a failed unenrolment. A suppressed emitter is normally unenrolled outright.
	if (!EmitterComp->PassiveEmissionEnabledInternal.Get())
	{
		return EPointsResult::NotEmitting;
	}

	// Each point is an `origin`, so resolving it is Verse work a field read cannot replace.
	const verse::FExecutionContext& Context = verse::FExecutionContext::GetActiveContext();
	const USightProxyRegistry::FSenseCallScope SenseCallScope(Cast<USightProxyRegistry>(GetOuter()));

	TArray<FVVector3> Positions;
	EVerseNativeCallResult CallResult = EVerseNativeCallResult::Valid;
	const AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
	{
		CallResult = EmitterComp->GetVisibilityPositions(Context, Positions);
	});

	// A Verse runtime error leaves the transaction intact but the points unresolved.
	if (AutoRTFM::HasAborted(Result) || CallResult != EVerseNativeCallResult::Valid)
	{
		// Contributes no visible point this query. Asked again on the next.
		UE_LOGF(LogSightPerception, Verbose,
			"Sight emitter %ls: visibility-point resolve aborted; holding the previous verdict for this query.",
			*EmitterComp->GetName());
		return EPointsResult::Aborted;
	}

	// Verse vector3 is left/up/forward and oppositely wound, so it must go through ToFVector.
	OutPositions.Reserve(Positions.Num());
	for (const FVVector3& Position : Positions)
	{
		OutPositions.Add(VerseSpatialMath::ToFVector(Position));
	}
	return EPointsResult::Resolved;
}

void USightPerceivable::AddOwningActorExclusion(const UWorld* World, const verse::entity* Entity, FCollisionQueryParams& OutParams)
{
	const UActorEntitySubsystem* ActorEntities = (World && Entity) ? UActorEntitySubsystem::Get(World) : nullptr;
	if (!ActorEntities)
	{
		return;
	}

	// FindActorForEntity looks one parent up only, so an entity nested deeper under an actor-backed entity takes the
	// nearest actor above it. The walk stops at the simulation entity: an actor above it does not own this entity.
	for (const verse::entity* Current = Entity; Current && !Current->IsA<verse::simulation_entity>(); Current = Current->GetParentNative())
	{
		if (const AActor* Actor = ActorEntities->FindActorForEntity(Current))
		{
			OutParams.AddIgnoredActor(Actor);
			return;
		}
	}
}

void USightPerceivable::AddEntityBodyExclusions(verse::entity* Entity, FCollisionQueryParams& OutParams)
{
	if (!Entity)
	{
		return;
	}

	TArray<Chaos::FPhysicsObject*> PhysicsObjects;
	for (const TNonNullPtr<verse::component>& Comp : Entity->GetComponents())
	{
		verse::FVerseRigidBody* Body = nullptr;
		if (verse::mesh_component* Mesh = Cast<verse::mesh_component>(Comp.Get()))
		{
			Body = Mesh->GetVerseRigidBody();
			if (!Body)
			{
				// A mesh_component physics implementation without a rigid body (a packed mesh) creates its bodies through an
				// IPhysicsBodyInstanceOwner whose source object is the component, so their shapes carry its id as owner id.
				OutParams.AddIgnoredSourceObject(Mesh);
			}
		}
		else if (verse::rigid_body_component* Rigid = Cast<verse::rigid_body_component>(Comp.Get()))
		{
			Body = Rigid->GetVerseRigidBody();
		}

		if (Body)
		{
			PhysicsObjects.Append(Body->GetAllPhysicsObjects());
		}
	}

	if (PhysicsObjects.IsEmpty())
	{
		return;
	}

	// Entity bodies have no UPrimitiveComponent, so they are ignored by owner id taken from their shapes.
	FLockedReadPhysicsObjectExternalInterface Interface = FPhysicsObjectExternalInterface::LockRead(PhysicsObjects);
	verse::AddIgnoreActorsToQueryParamsFromShapes(Interface->GetAllThreadShapes(PhysicsObjects), OutParams);
}

USightPerceivable::EPointsResult USightPerceivable::ResolveVisibilityPosition(int32 Index, FVector& OutPosition) const
{
	verse::sight_emitter_component* EmitterComp = Cast<verse::sight_emitter_component>(Emitter.Get());
	if (!EmitterComp || !EmitterComp->PassiveEmissionEnabledInternal.Get())
	{
		return EPointsResult::NotEmitting;
	}

	const verse::FExecutionContext& Context = verse::FExecutionContext::GetActiveContext();
	const USightProxyRegistry::FSenseCallScope SenseCallScope(Cast<USightProxyRegistry>(GetOuter()));

	TOptional<FVVector3> Position;
	EVerseNativeCallResult CallResult = EVerseNativeCallResult::Valid;
	const AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
	{
		CallResult = EmitterComp->GetVisibilityPositionAt(Context, Index, Position);
	});

	if (AutoRTFM::HasAborted(Result) || CallResult != EVerseNativeCallResult::Valid)
	{
		return EPointsResult::Aborted;
	}
	if (!Position.IsSet())
	{
		return EPointsResult::NotEmitting;
	}
	OutPosition = VerseSpatialMath::ToFVector(*Position);
	return EPointsResult::Resolved;
}

bool USightPerceivable::IsReachable(const TArray<FHitResult>& Hits) const
{
	// Both parties' bodies are excluded, so any blocking hit is a real occluder; the trace stops at the first.
	for (const FHitResult& Hit : Hits)
	{
		if (Hit.bBlockingHit)
		{
			return false;
		}
	}
	return true;
}

bool USightPerceivable::RequestNextTrace(FPendingSightTrace&& Pending)
{
	verse::component* EmitterComp = Emitter.Get();
	UWorld* World = EmitterComp ? EmitterComp->GetWorld() : nullptr;
	if (!World || Pending.RemainingPoints.IsEmpty() || !Pending.Delegate.IsBound())
	{
		return false;
	}

	if (!TraceDelegate.IsBound())
	{
		TraceDelegate.BindUObject(this, &USightPerceivable::OnAsyncTraceProcessed);
	}

	// Multi so the completion can step past the emitter's and observer's own bodies.
	const FTraceHandle Handle = World->AsyncLineTraceByChannel(EAsyncTraceType::Multi,
		Pending.ObserverLocation, Pending.RemainingPoints[0], GetSightTraceChannel(), Pending.Params,
		FCollisionResponseParams::DefaultResponseParam, &TraceDelegate);
	if (!Handle.IsValid())
	{
		return false;
	}

	PendingTraces.Add(Handle, MoveTemp(Pending));
	return true;
}

void USightPerceivable::OnAsyncTraceProcessed(const FTraceHandle& Handle, FTraceDatum& Datum)
{
	FPendingSightTrace Pending;
	if (!PendingTraces.RemoveAndCopyValue(Handle, Pending))
	{
		return;
	}

	// Reported as the query's UserData to seed the next start point: the point that resolved, or the next to try.
	const int32 Index = Pending.RemainingIndices.IsEmpty() ? 0 : Pending.RemainingIndices[0];
	if (IsReachable(Datum.OutHits))
	{
		ClearHolds(Pending.QueryID);
		Pending.Delegate.ExecuteIfBound(Pending.QueryID, /*bIsVisible*/ true, 1.f, Datum.End, Index);
		return;
	}

	// Blocked at this point. Try the next one, still under the single request already budgeted.
	Pending.RemainingPoints.RemoveAt(0, EAllowShrinking::No);
	Pending.RemainingIndices.RemoveAt(0, EAllowShrinking::No);

	// Every point was blocked, which is a final answer whatever the detector's transform is by now.
	if (Pending.RemainingPoints.IsEmpty())
	{
		ClearHolds(Pending.QueryID);
		Pending.Delegate.ExecuteIfBound(Pending.QueryID, /*bIsVisible*/ false, 0.f, FAISystem::InvalidLocation, 0);
		return;
	}

	// A chain step runs later, so a Verse detector's location is re-read; an actor listener keeps the query's.
	if (Pending.bObserverIsVerseDetector)
	{
		const USightObserver* Observer = Pending.Observer.Get();
		FVector RefreshedLocation = FAISystem::InvalidLocation;
		if (Observer)
		{
			FVector Direction;
			Observer->GetLocationAndDirection(RefreshedLocation, Direction);
		}

		// A detector that has lost its transform, or gone, cannot be traced from: not an answer, so the previous verdict stands.
		if (!FAISystem::IsValidLocation(RefreshedLocation))
		{
			const int32 NextToTry = Pending.RemainingIndices.IsEmpty() ? 0 : Pending.RemainingIndices[0];
			const bool bHold = ConsumeHold(Pending.QueryID, Pending.bWasVisible);
			Pending.Delegate.ExecuteIfBound(Pending.QueryID, bHold, bHold ? 1.f : 0.f, FAISystem::InvalidLocation, NextToTry);
			return;
		}
		Pending.ObserverLocation = RefreshedLocation;
	}

	while (!Pending.RemainingIndices.IsEmpty())
	{
		FVector Fresh;
		const EPointsResult Resolve = ResolveVisibilityPosition(Pending.RemainingIndices[0], Fresh);
		if (Resolve == EPointsResult::Aborted)
		{
			// Could not be evaluated, as on the first trace: the previous verdict stands and this point is tried next query.
			const bool bHold = ConsumeHold(Pending.QueryID, Pending.bWasVisible);
			Pending.Delegate.ExecuteIfBound(Pending.QueryID, bHold, bHold ? 1.f : 0.f,
				FAISystem::InvalidLocation, Pending.RemainingIndices[0]);
			return;
		}
		if (Resolve == EPointsResult::Resolved)
		{
			Pending.RemainingPoints[0] = Fresh;
			break;
		}
		Pending.RemainingPoints.RemoveAt(0, EAllowShrinking::No);
		Pending.RemainingIndices.RemoveAt(0, EAllowShrinking::No);
	}

	// Read after the skip loop, so it names a point the chain has not already rejected.
	const int32 NextToTry = Pending.RemainingIndices.IsEmpty() ? 0 : Pending.RemainingIndices[0];

	if (!Pending.RemainingPoints.IsEmpty())
	{
		FOnPendingVisibilityQueryProcessedDelegate Delegate = Pending.Delegate;
		const FAISightQueryID QueryID = Pending.QueryID;
		const bool bWasVisible = Pending.bWasVisible;
		if (RequestNextTrace(MoveTemp(Pending)))
		{
			return;
		}
		// The chain cannot continue: not an answer, so the previous verdict stands.
		const bool bHold = ConsumeHold(QueryID, bWasVisible);
		Delegate.ExecuteIfBound(QueryID, bHold, bHold ? 1.f : 0.f, FAISystem::InvalidLocation, NextToTry);
		return;
	}

	ClearHolds(Pending.QueryID);
	Pending.Delegate.ExecuteIfBound(Pending.QueryID, /*bIsVisible*/ false, 0.f, FAISystem::InvalidLocation, NextToTry);
}

UAISense_Sight::EVisibilityResult USightPerceivable::HoldPreviousVerdict(const FCanBeSeenFromContext& Context, FVector& OutSeenLocation) const
{
	// Left invalid so the sense keeps the location it already had.
	OutSeenLocation = FAISystem::InvalidLocation;

	const bool bWasVisible = Context.bWasVisible != nullptr && *Context.bWasVisible;
	return ConsumeHold(Context.SightQueryID, bWasVisible)
		? UAISense_Sight::EVisibilityResult::Visible
		: UAISense_Sight::EVisibilityResult::NotVisible;
}

bool USightPerceivable::ConsumeHold(const FAISightQueryID& QueryID, bool bWasVisible) const
{
	if (!bWasVisible)
	{
		ClearHolds(QueryID);
		return false;
	}

	if (++HoldsByObserver.FindOrAdd(QueryID.ObserverId) > MaxConsecutiveHolds)
	{
		// Stop believing it.
		ClearHolds(QueryID);
		UE_LOGF(LogSightPerception, Warning,
			"Sight emitter %ls: inputs have been unevaluable for %d queries by one observer; reporting the "
			"detection lost.",
			*GetName(), MaxConsecutiveHolds);
		return false;
	}
	return true;
}

void USightPerceivable::ClearHolds(const FAISightQueryID& QueryID) const
{
	HoldsByObserver.Remove(QueryID.ObserverId);
}

UAISense_Sight::EVisibilityResult USightPerceivable::CanBeSeenFrom(const FCanBeSeenFromContext& Context,
	FVector& OutSeenLocation, int32& OutNumberOfLoSChecksPerformed, int32& OutNumberOfAsyncLosCheckRequested,
	float& OutSightStrength, int32* UserData, const FOnPendingVisibilityQueryProcessedDelegate* Delegate)
{
	OutNumberOfAsyncLosCheckRequested = 0;

	verse::component* EmitterComp = Emitter.Get();
	if (!EmitterComp)
	{
		ClearHolds(Context.SightQueryID);
		return UAISense_Sight::EVisibilityResult::NotVisible;
	}

	verse::entity* EmitterEntity = EmitterComp->GetEntity();
	UWorld* World = EmitterComp->GetWorld();
	if (!EmitterEntity || !World)
	{
		ClearHolds(Context.SightQueryID);
		return UAISense_Sight::EVisibilityResult::NotVisible;
	}

	const USightObserver* SightObserver = Cast<USightObserver>(Context.Observer);
	verse::entity* ObserverEntity = SightObserver ? SightObserver->GetDetectorEntity() : nullptr;

	// A detector does not perceive its own entity.
	if (ObserverEntity != nullptr && ObserverEntity == EmitterEntity)
	{
		ClearHolds(Context.SightQueryID);
		return UAISense_Sight::EVisibilityResult::NotVisible;
	}

	// Entities in different simulations cannot perceive one another.
	if (ObserverEntity)
	{
		const FObjectKey EmitterSim(ASimulationEntity::GetSimulationEntity(EmitterEntity));
		const FObjectKey ObserverSim(ASimulationEntity::GetSimulationEntity(ObserverEntity));
		if (EmitterSim != ObserverSim)
		{
			ClearHolds(Context.SightQueryID);
			return UAISense_Sight::EVisibilityResult::NotVisible;
		}
	}

	// Filters gate visibility, so they run before the traces and are re-asked every query.
	if (SightObserver)
	{
		const USightObserver::EFilterVerdict Verdict = SightObserver->AnySubscriberAccepts(EmitterComp);
		if (Verdict == USightObserver::EFilterVerdict::Indeterminate)
		{
			return HoldPreviousVerdict(Context, OutSeenLocation);
		}
		if (Verdict == USightObserver::EFilterVerdict::Rejected)
		{
			ClearHolds(Context.SightQueryID);
			return UAISense_Sight::EVisibilityResult::NotVisible;
		}
	}

	TArray<FVector> Positions;
	const EPointsResult PointsResult = GatherVisibilityPositions(Positions);
	if (PointsResult == EPointsResult::Aborted)
	{
		// EVisibilityResult has no "no opinion", so a transient abort holds the previous verdict.
		return HoldPreviousVerdict(Context, OutSeenLocation);
	}

	// Not emitting, or emitting from nowhere, is a real answer.
	if (PointsResult == EPointsResult::NotEmitting || Positions.IsEmpty())
	{
		ClearHolds(Context.SightQueryID);
		return UAISense_Sight::EVisibilityResult::NotVisible;
	}

	// Complex, as UAISense_Sight does for actors: simple collision is often absent or looser.
	FCollisionQueryParams Params(SCENE_QUERY_STAT(VerseSightLoS), /*bTraceComplex*/ true, Context.IgnoreActor);

	// Neither party occludes itself. The trace reports only up to the first blocking hit.
	AddEntityBodyExclusions(EmitterEntity, Params);
	AddOwningActorExclusion(World, EmitterEntity, Params);

	if (Context.Observer)
	{
		// The actor-agnostic form, so it still applies when the observer has no actor.
		Context.Observer->AddLineOfSightExclusions(Params);
	}

	// Start from the point that resolved last time, so a steadily visible target settles on one trace.
	const int32 StartIndex = (UserData && Positions.IsValidIndex(*UserData)) ? *UserData : 0;
	TArray<FVector> Ordered;
	TArray<int32> OrderedIndices;
	Ordered.Reserve(Positions.Num());
	OrderedIndices.Reserve(Positions.Num());
	for (int32 Offset = 0; Offset < Positions.Num(); ++Offset)
	{
		const int32 Index = (StartIndex + Offset) % Positions.Num();
		Ordered.Add(Positions[Index]);
		OrderedIndices.Add(Index);
	}

	if (GUseAsyncTraces && Delegate != nullptr)
	{
		FPendingSightTrace Pending;
		Pending.QueryID = Context.SightQueryID;
		Pending.Delegate = *Delegate;
		Pending.ObserverLocation = Context.ObserverLocation;
		Pending.Observer = SightObserver;
		Pending.bObserverIsVerseDetector = SightObserver != nullptr;
		Pending.bWasVisible = Context.bWasVisible != nullptr && *Context.bWasVisible;
		Pending.Params = Params;
		Pending.RemainingPoints = MoveTemp(Ordered);
		Pending.RemainingIndices = MoveTemp(OrderedIndices);

		if (RequestNextTrace(MoveTemp(Pending)))
		{
			// One request however many points the chain tries; the rest are issued from the completion.
			++OutNumberOfAsyncLosCheckRequested;
			return UAISense_Sight::EVisibilityResult::Pending;
		}

		// Nothing started, so the synchronous path answers. Pending keeps its points on failure.
		Ordered = MoveTemp(Pending.RemainingPoints);
		OrderedIndices = MoveTemp(Pending.RemainingIndices);
	}

	TArray<FHitResult> Hits;
	for (int32 Offset = 0; Offset < Ordered.Num(); ++Offset)
	{
		Hits.Reset();
		World->LineTraceMultiByChannel(Hits, Context.ObserverLocation, Ordered[Offset], GetSightTraceChannel(), Params);
		++OutNumberOfLoSChecksPerformed;

		if (IsReachable(Hits))
		{
			if (UserData)
			{
				*UserData = OrderedIndices[Offset];
			}
			OutSeenLocation = Ordered[Offset];
			// The engine's stimulus strength, not the emitter's Clarity, which is produced Verse-side.
			OutSightStrength = 1.f;
			ClearHolds(Context.SightQueryID);
			return UAISense_Sight::EVisibilityResult::Visible;
		}
	}

	ClearHolds(Context.SightQueryID);
	return UAISense_Sight::EVisibilityResult::NotVisible;
}
