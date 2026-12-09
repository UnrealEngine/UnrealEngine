// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SpatialSenseProxy.h"

#include "ActorEntitySubsystem.h"
#include "AutoRTFM.h"
#include "Bounded.h"
#include "Collision/CollisionQuery.h"
#include "CollisionQueryParams.h"
#include "Component.h"
#include "Engine/OverlapResult.h"
#include "Engine/SkinnedAsset.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EntityVerseEngineSubsystem.h"
#include "ExecutionEngine.h"
#include "ExecutionManager.h"
#include "GenericTeamAgentInterface.h"
#include "HearingPerceptionComponents.h"
#include "Math/Box.h"
#include "MeshEntityComponent.h"
#include "Misc/ScopeExit.h"
#include "Perception.sense_detection_state.gen.h"
#include "Perception.spatial_sense_detector.gen.h"
#include "Perception.spatial_sense_emitter.gen.h"
#include "Physics/VersePhysicsScene.h"
#include "Physics/VerseRigidBody.h"
#include "PhysicsSceneComponent.h"
#include "SimulationEntity.h"
#include "TransformEntityComponent.h"
#include "Utils/ContentScopeRepository.h"
#include "VersePerceptionTrace.h"

DEFINE_LOG_CATEGORY_STATIC(LogSpatialSenseProxy, Log, All);

#if VERSEPERCEPTION_TRACE_ENABLED
namespace SpatialSenseProxyLocals
{
	/** World location of Component's entity, or zero when it has none. */
	FVector GetEntityLocation(const verse::component& Component)
	{
		const verse::entity* Entity = Component.GetEntity();
		const verse::transform_component* Transform = Entity ? verse::transform_component::GetNearestTransformComponent(Entity) : nullptr;
		return Transform ? Transform->GetGlobalFTransformUntracked().GetLocation() : FVector::ZeroVector;
	}

	/** Records a creator spatial sense's delivered transition for the Rewind Debugger. */
	void RecordSpatialTransition(const verse::component& Detector, const verse::component& Emitter, Esense_detection_state State)
	{
		if (!UE::VersePerception::Trace::IsRecording())
		{
			return;
		}
		UE::VersePerception::Trace::FTransition Transition;
		Transition.Detector = &Detector;
		Transition.Emitter = &Emitter;
		Transition.DetectedEntity = Emitter.GetEntity();
		Transition.Sense = UE::VersePerception::Trace::ESense::Spatial;
		Transition.State = State == Esense_detection_state::Instant
			? UE::VersePerception::Trace::EState::Instant
			: (State == Esense_detection_state::Active ? UE::VersePerception::Trace::EState::Active : UE::VersePerception::Trace::EState::Inactive);
		Transition.Position = GetEntityLocation(Emitter);
		Transition.DetectorPosition = GetEntityLocation(Detector);
		UE::VersePerception::Trace::OutputTransition(Transition);
	}
}
#endif

void USpatialSenseProxy::Initialize(verse::component* InComponent, USpatialSenseProxyRegistry* InRegistry)
{
	Component = InComponent;
	Registry = InRegistry;
	// This proxy now points at a different component, so a stamp from before must never match one from after.
	ResetStampCache();
	++StampGeneration;
}

void USpatialSenseProxy::BeginDestroy()
{
	if (!IsEngineExitRequested())
	{
		UnregisterRegionChangedConnector();
	}
	Super::BeginDestroy();
}

void USpatialSenseProxy::ResetStampCache() const
{
	StampCache.Reset();
	UnregisterRegionChangedConnector();
}

void USpatialSenseProxy::UnregisterRegionChangedConnector() const
{
	if (RegionChangedConnector.IsConnected())
	{
		if (FExecutionManager* ExecutionManager = FExecutionManager::TryGet())
		{
			ExecutionManager->Unregister(RegionChangedConnector);
		}
	}
}

verse::component* USpatialSenseProxy::GetComponent() const
{
	return Component.Get();
}

FVector USpatialSenseProxy::GetPerceptionLocation() const
{
	FSenseRegion Region;
	return GetSenseRegion(Region) ? FVector(Region.Point) : FVector::ZeroVector;
}

FGenericTeamId USpatialSenseProxy::GetPerceptionTeamId() const
{
	// Entities carry no engine team. Filtering by affiliation is the subscriber's job, as it is for sight.
	return FGenericTeamId::NoTeam;
}

bool UE::VersePerception::ResolveSpatialSenseRegion(const verse::component& Participant, FSenseRegion& OutRegion)
{
	TOptional<verse::mesh_component*> VolumeMesh;
	return ResolveSpatialSenseRegion(Participant, OutRegion, VolumeMesh);
}

bool UE::VersePerception::ResolveSpatialSenseRegion(const verse::component& Participant, FSenseRegion& OutRegion, TOptional<verse::mesh_component*>& OutVolumeMesh)
{
	OutRegion = FSenseRegion{};
	OutVolumeMesh.Reset();

	verse::entity* Entity = Participant.GetEntity();
	if (!Entity)
	{
		return false;
	}

	// A mesh makes this a volume; queryable only decides if containment refines past the AABB.
	if (verse::mesh_component* Mesh = Entity->GetComponentByType<verse::mesh_component>())
	{
		FBoundedBox LocalBox;
		Mesh->GetBoundedLocalBox(LocalBox);
		if (LocalBox.bValid)
		{
			const FTransform MeshTransform = Mesh->GetTransform();
			const FBox Box = FBoundedBox::ToFBox(LocalBox).TransformBy(MeshTransform);
			OutRegion.Point = FVector3f(MeshTransform.GetLocation());
			OutRegion.AabbMin = FVector3f(Box.Min);
			OutRegion.AabbMax = FVector3f(Box.Max);
			OutRegion.bVolume = true;
			OutRegion.bQueryable = Mesh->IsQueryable({});
			OutVolumeMesh = Mesh;
			return true;
		}

		// Unresolved local bounds stay unresolved, so a real volume is not reported as a point.
		return false;
	}

	// No mesh_component: the region is a bare point at the entity transform.
	if (const verse::transform_component* Transform = verse::transform_component::GetNearestTransformComponent(Entity))
	{
		OutRegion.Point = FVector3f(Transform->GetGlobalFTransform().GetLocation());
		OutRegion.AabbMin = OutRegion.Point;
		OutRegion.AabbMax = OutRegion.Point;
		return true;
	}

	return false;
}

bool USpatialSenseProxy::GetSenseRegion(FSenseRegion& OutRegion) const
{
	const verse::component* SenseComponent = Component.Get();
	if (!SenseComponent)
	{
		OutRegion = FSenseRegion{};
		return false;
	}
	TOptional<verse::mesh_component*> VolumeMesh;
	const bool bResolved = UE::VersePerception::ResolveSpatialSenseRegion(*SenseComponent, OutRegion, VolumeMesh);
	// If the mesh was added or removed, the stamp cache is out of date, and this may be the first place that notices.
	if (StampCache && (VolumeMesh.IsSet() ? VolumeMesh.GetValue() : nullptr) != StampCache->Mesh.Get())
	{
		ResetStampCache();
	}
	return bResolved;
}

bool USpatialSenseProxy::FStampCache::IsCurrentFor(const verse::entity& InEntity) const
{
	const verse::transform_component* PlacingTransform = Transform.Get();
	if (Entity.Get() != &InEntity || !PlacingTransform || bBodyPending || !(TransformConnector == PlacingTransform->GetTransformChangedConnector()))
	{
		return false;
	}
	if (bRegionIsMesh)
	{
		// An uninitialized mesh unregisters its connector, so this comparison fails. Removing it sends a signal.
		const verse::mesh_component* RegionMesh = Mesh.Get();
		if (!RegionMesh || !(MeshConnector == RegionMesh->GetMeshChangedConnector()))
		{
			return false;
		}
	}
	// A mesh added to a point region sends no signal, so look for one.
	else if (InEntity.GetComponentByType<verse::mesh_component>())
	{
		return false;
	}
	// Reparenting, or adding a transform between the entity and the watched transform, moves the region without signaling the watched transform.
	for (int32 Index = 0; Index + 1 < Ancestry.Num(); ++Index)
	{
		const verse::entity* ChainEntity = Ancestry[Index].Get();
		if (!ChainEntity || ChainEntity->GetParentNative() != Ancestry[Index + 1].Get() || ChainEntity->GetComponentByType<verse::transform_component>())
		{
			return false;
		}
	}
	return true;
}

void USpatialSenseProxy::RebuildStampCache(verse::entity& Entity, FExecutionManager& ExecutionManager) const
{
	UnregisterRegionChangedConnector();
	FStampCache NewCache;
	NewCache.Generation = ++StampGeneration;
	NewCache.Entity = &Entity;
	// Watch the transform GetSenseRegion uses: the entity's own if it has a mesh, otherwise the nearest one up the tree.
	const verse::mesh_component* RegionMesh = Entity.GetComponentByType<verse::mesh_component>();
	NewCache.Mesh = RegionMesh;
	NewCache.bRegionIsMesh = RegionMesh != nullptr;
	if (RegionMesh)
	{
		NewCache.Transform = Entity.GetComponentByType<verse::transform_component>();
	}
	else
	{
		const verse::entity* CurrentEntity = &Entity;
		while (CurrentEntity && !CurrentEntity->GetComponentByType<verse::transform_component>())
		{
			NewCache.Ancestry.Add(CurrentEntity);
			CurrentEntity = CurrentEntity->GetParentNative();
		}
		NewCache.Transform = CurrentEntity ? CurrentEntity->GetComponentByType<verse::transform_component>() : nullptr;
		if (CurrentEntity)
		{
			NewCache.Ancestry.Add(CurrentEntity);
		}
	}
	// An entity has at most one mesh_component, so this is the only body the containment query can hit.
	NewCache.bBodyPending = RegionMesh && RegionMesh->IsBodyPending();
	// A skinned mesh's bounds and bodies move with its animation, even when the transform does not move.
	const UObject* RegionMeshAsset = RegionMesh ? RegionMesh->GetUEAsset() : nullptr;
	NewCache.bVolatile = NewCache.bBodyPending || (RegionMeshAsset && RegionMeshAsset->IsA<USkinnedAsset>());
	// An entity that represents an actor, or one of its components, uses the actor's collision, which can move without the entity moving.
	const USpatialSenseProxyRegistry* OwningRegistry = Registry.Get();
	const UWorld* World = OwningRegistry ? OwningRegistry->GetWorld() : nullptr;
	if (const UActorEntitySubsystem* ActorEntitySubsystem = World ? World->GetSubsystem<UActorEntitySubsystem>() : nullptr)
	{
		AActor* Actor = nullptr;
		USceneComponent* ActorComponent = nullptr;
		ActorEntitySubsystem->FindActorAndComponentForEntity(&Entity, Actor, ActorComponent);
		// The lookup also returns the actor for a plain child entity of that actor, which does not represent anything itself.
		const bool bFrontsActor = ActorComponent || (Actor && ActorEntitySubsystem->FindActorForEntity(Entity.GetParentNative()) != Actor);
		NewCache.bVolatile |= bFrontsActor;
	}
	NewCache.Simulation = ASimulationEntity::GetSimulationEntity(&Entity);

	const verse::transform_component* PlacingTransform = NewCache.Transform.Get();
	if (PlacingTransform && PlacingTransform->IsInitialized())
	{
		// Update the transform first, so a parent's pending move signals before the serial is read.
		PlacingTransform->GetGlobalTransformUntracked();
		NewCache.TransformConnector = FUpdateConnectorWeak(PlacingTransform->GetTransformChangedConnector());
		FUpdateDependencies Dependencies;
		Dependencies.SignaledBy.Add(NewCache.TransformConnector);
		if (RegionMesh)
		{
			NewCache.MeshConnector = FUpdateConnectorWeak(RegionMesh->GetMeshChangedConnector());
			NewCache.MeshSignalSerial = ExecutionManager.GetSignalSerial(NewCache.MeshConnector);
			Dependencies.SignaledBy.Add(NewCache.MeshConnector);
		}
		RegionChangedConnector = ExecutionManager.RegisterSyncNode(TEXT("SenseRegionChanged"), /*bSignalable*/ false, Dependencies);
		NewCache.RegionSignalSerial = ExecutionManager.GetSignalSerial(RegionChangedConnector);
	}
	StampCache = MoveTemp(NewCache);
}

bool USpatialSenseProxy::GetSenseRegionStamp(FSenseRegionStamp& OutStamp) const
{
	verse::component* SenseComponent = Component.Get();
	verse::entity* Entity = SenseComponent ? SenseComponent->GetEntity() : nullptr;
	FExecutionManager* ExecutionManager = FExecutionManager::TryGet();
	if (!Entity || !ExecutionManager)
	{
		return false;
	}

	// An uninitialized transform has no connector, so nothing would signal a change made while it is uninitialized.
	if (StampCache)
	{
		const verse::transform_component* CachedTransform = StampCache->Transform.Get();
		if (CachedTransform && !CachedTransform->IsInitialized())
		{
			ResetStampCache();
			return false;
		}
	}

	// Only rebuild, which scans the components, when the cache no longer matches the entity. This keeps unchanged rows cheap.
	if (!StampCache || !StampCache->IsCurrentFor(*Entity))
	{
		RebuildStampCache(*Entity, *ExecutionManager);
	}
	else
	{
		FStampCache& Cache = *StampCache;
		const verse::transform_component* PlacingTransform = Cache.Transform.Get();
		// Update the transform first, so a parent's pending move signals before the serial is read.
		PlacingTransform->GetGlobalTransformUntracked();
		// An unchanged row only reads this one node, which the transform and the mesh both signal.
		uint64 RegionSignalSerial = 0;
		if (ExecutionManager->NeedsUpdate(RegionChangedConnector, Cache.RegionSignalSerial, &RegionSignalSerial))
		{
			// No new serial means every connector it listens to was unregistered, so rebuild.
			bool bRebuild = RegionSignalSerial == Cache.RegionSignalSerial;
			Cache.RegionSignalSerial = RegionSignalSerial;
			// A move only needs the new serial. A mesh change can change what the cache holds, so rebuild.
			const verse::mesh_component* CachedMesh = Cache.Mesh.Get();
			if (!bRebuild && CachedMesh && ExecutionManager->NeedsUpdate(CachedMesh->GetMeshChangedConnector(), Cache.MeshSignalSerial))
			{
				bRebuild = true;
			}
			if (bRebuild)
			{
				RebuildStampCache(*Entity, *ExecutionManager);
			}
		}
	}

	// Without a simulation entity the query uses the root simulation, which this cache does not track, so give no stamp.
	const FStampCache& Cache = *StampCache;
	if (Cache.bVolatile || !Cache.Transform.IsValid() || !RegionChangedConnector.IsConnected() || !Cache.Simulation.IsValid()
		|| (Cache.bRegionIsMesh && !Cache.MeshConnector.IsConnected()))
	{
		return false;
	}

	OutStamp.Source = Cache.Generation;
	OutStamp.Transform = Cache.RegionSignalSerial;
	const USpatialSenseProxyRegistry* OwningRegistry = Registry.Get();
	OutStamp.Containment = OwningRegistry ? OwningRegistry->GetContainmentEpoch() : 0;
	return true;
}

FObjectKey USpatialSenseProxy::GetPerceptionOwner() const
{
	// The entity, not this proxy: a component gets a proxy each, and the entity is the shared subject.
	verse::component* Comp = Component.Get();
	return FObjectKey(Comp ? Comp->GetEntity() : nullptr);
}

bool USpatialSenseProxy::SenseRegionContainsPoint(const FVector3f& Point) const
{
	verse::component* Comp = Component.Get();
	USpatialSenseProxyRegistry* Reg = Registry.Get();
	if (!Comp || !Reg)
	{
		return false;
	}
	verse::entity* Entity = Comp->GetEntity();
	verse::mesh_component* Mesh = Entity ? Entity->GetComponentByType<verse::mesh_component>() : nullptr;
	const verse::FVerseRigidBody* Body = Mesh ? Mesh->GetVerseRigidBody() : nullptr;
	if (!Body)
	{
		return false;
	}

	// Answered from a shared cache, so one point asked about repeatedly costs one shape query.
	return Reg->IsPointContainedBy(Entity, Point, Body->GetCollisionChannel());
}

bool USpatialSenseProxy::OnSpatialTransition(const FPerceptionTarget& Other, bool bBegan, bool bInstant)
{
	verse::component* Detector = Component.Get();
	verse::entity* DetectorEntity = Detector ? Detector->GetEntity() : nullptr;
	if (!DetectorEntity)
	{
		// The detector is gone, so no later attempt finds one and a retry repeats every tick.
		return true;
	}

	const USpatialSenseProxy* OtherProxy = Cast<USpatialSenseProxy>(Other.GetObject());
	verse::component* Emitter = OtherProxy ? OtherProxy->GetComponent() : nullptr;
	if (!Emitter)
	{
		// Permanent: the handler takes the emitter by reference and there is none. Once per departed emitter.
		UE_LOGF(LogSpatialSenseProxy, Warning,
			"Spatial detector %ls: a transition names an emitter component that has already gone, so it "
			"cannot be delivered and any detection it would have closed stays open.",
			*Detector->GetName());
		return true;
	}

	const Esense_detection_state State = bInstant
		? Esense_detection_state::Instant
		: (bBegan ? Esense_detection_state::Active : Esense_detection_state::Inactive);

	// Each sense derives from component plus its interface, so the instances are built from the bases.
	TInterfaceInstance<verse::spatial_sense_detector> DetectorInst(Detector);
	TInterfaceInstance<verse::spatial_sense_emitter> EmitterInst(Emitter);

	// The engine tick carries no content scope, so the detector's own is set before Verse runs.
	UContentScopeRepository::FScopeGuard ScopeGuard(
		UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(),
		ASimulationEntity::GetEntityOwner(DetectorEntity));
	const verse::FExecutionContext& Context = verse::FExecutionContext::GetActiveContext();
	const AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
	{
#if VERSEPERCEPTION_TRACE_ENABLED
		// Recorded first, so a handler that unregisters itself records its reset after this transition.
		// Hearing records its own, because a hearing detection also needs the emitter's passive emission on.
		if (!Detector->IsA<verse::hearing_detector_component>())
		{
			SpatialSenseProxyLocals::RecordSpatialTransition(*Detector, *Emitter, State);
		}
#endif
		DetectorInst->OnSpatialChange(Context, EmitterInst, State);
	});

	// Verse has just run and may have moved participants, so cached containment is stale.
	if (const USpatialSenseProxyRegistry* Reg = Registry.Get())
	{
		Reg->InvalidateContainmentCache();
	}

	if (!AutoRTFM::HasAborted(Result))
	{
		// A success clears the run, so an occasional abort never accumulates.
		ConsecutiveAborts = 0;
		bReportedAbortRun = false;

	}

	if (AutoRTFM::HasAborted(Result))
	{
		if (Result == AutoRTFM::ETransactionResult::AbortedByLanguage)
		{
			// Deterministic, so every retry aborts alike: treated as delivered and reported once.
			USpatialSenseProxyRegistry* Reg = Registry.Get();
			if (Reg && Reg->ClaimLanguageAbortReport(Detector, ESpatialAbortHandler::SpatialTransition))
			{
				UE_LOGF(LogSpatialSenseProxy, Error,
					"Spatial detector %ls: OnSpatialChange cannot run transactionally, so no detection reaches "
					"Verse. This detector will miss detections for the rest of the session.",
					*Detector->GetName());
			}
			return true;
		}

		// Transient, so the registry rolls back and the next sweep re-queues. A run is reported once.
		++ConsecutiveAborts;
		if (ConsecutiveAborts >= AbortRunToReport && !bReportedAbortRun)
		{
			bReportedAbortRun = true;
			UE_LOGF(LogSpatialSenseProxy, Warning,
				"Spatial detector %ls: OnSpatialChange has aborted %d times in a row, so it is receiving no "
				"detections. The transitions are still being retried.",
				*Detector->GetName(), ConsecutiveAborts);
		}

		UE_LOGF(LogSpatialSenseProxy, Verbose,
			"Spatial detector %ls: OnSpatialChange aborted; transition not delivered, will retry.",
			*Detector->GetName());
		return false;
	}
	return true;
}

//////////////////////////////////////////////////////////////////////////
// USpatialSenseProxyRegistry

void USpatialSenseProxyRegistry::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	Super::AddReferencedObjects(InThis, Collector);

	USpatialSenseProxyRegistry* This = CastChecked<USpatialSenseProxyRegistry>(InThis);
	for (TPair<TWeakObjectPtr<verse::component>, TObjectPtr<USpatialSenseProxy>>& Pair : This->Proxies)
	{
		Collector.AddReferencedObject(Pair.Value, This);
	}
	// Outside Proxies by design, so it needs rooting here on its own.
	if (This->QueryProxy)
	{
		Collector.AddReferencedObject(This->QueryProxy, This);
	}
}

void USpatialSenseProxyRegistry::Deinitialize()
{
	Proxies.Empty();
	PointContainerCache.Empty();

	Super::Deinitialize();
}

bool USpatialSenseProxyRegistry::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TStatId USpatialSenseProxyRegistry::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(USpatialSenseProxyRegistry, STATGROUP_Tickables);
}

bool USpatialSenseProxyRegistry::IsTickable() const
{
	return Proxies.Num() > 0;
}

void USpatialSenseProxyRegistry::Tick(float DeltaTime)
{
	PruneDeadProxies();
}

void USpatialSenseProxyRegistry::PruneDeadProxies()
{
	const UWorld* World = GetWorld();
	UAIPerceptionSpatialRegistry* Spatial = World ? World->GetSubsystem<UAIPerceptionSpatialRegistry>() : nullptr;

	// Collect first, mutate second: unregistering re-enters this registry through the spatial one.
	TArray<TWeakObjectPtr<verse::component>> Dead;
	for (const TPair<TWeakObjectPtr<verse::component>, TObjectPtr<USpatialSenseProxy>>& Pair : Proxies)
	{
		if (!Pair.Key.IsValid())
		{
			Dead.Add(Pair.Key);
		}
	}

	for (const TWeakObjectPtr<verse::component>& DeadComp : Dead)
	{
		if (TObjectPtr<USpatialSenseProxy>* Proxy = Proxies.Find(DeadComp))
		{
			if (Spatial && *Proxy)
			{
				// Which role it held is not tracked, so both are attempted; each no-ops when it does not apply.
				const FPerceptionTarget Target = FPerceptionTarget::Make(*Proxy);
				const bool bWasRegistered = Spatial->IsRegistered(Target);
				Spatial->UnregisterEmitter(Target);
				Spatial->UnregisterDetector(Target);

				if (bWasRegistered)
				{
					// The component has gone, so a closing transition has no emitter instance left to name.
					UE_LOGF(LogSpatialSenseProxy, Warning,
						"Pruned a spatial participant that was destroyed without unregistering. Its "
						"OnEndSimulation did not release the registration, so the broadphase held a dead "
						"row until now and any detection it owed an end is dropped.");
				}
			}
			Proxies.Remove(DeadComp);
		}
	}
}

USpatialSenseProxyRegistry* USpatialSenseProxyRegistry::Get(verse::component* Comp)
{
	if (!Comp)
	{
		return nullptr;
	}
	const UWorld* World = Comp->GetWorld();
	return World ? World->GetSubsystem<USpatialSenseProxyRegistry>() : nullptr;
}

bool USpatialSenseProxyRegistry::ClaimLanguageAbortReport(verse::component* Comp, ESpatialAbortHandler Handler)
{
	if (!Comp)
	{
		return false;
	}

	// Swept here, not in PruneDeadProxies: the set outlives the proxy on purpose.
	for (auto It = LanguageAbortReported.CreateIterator(); It; ++It)
	{
		if (!It->Get<0>().IsValid())
		{
			It.RemoveCurrent();
		}
	}

	bool bAlready = false;
	LanguageAbortReported.Add(MakeTuple(TWeakObjectPtr<verse::component>(Comp), Handler), &bAlready);
	return !bAlready;
}

USpatialSenseProxy* USpatialSenseProxyRegistry::FindProxy(verse::component* Comp) const
{
	const TObjectPtr<USpatialSenseProxy>* Found = Proxies.Find(TWeakObjectPtr<verse::component>(Comp));
	return Found ? *Found : nullptr;
}

USpatialSenseProxy* USpatialSenseProxyRegistry::GetOrCreateProxy(verse::component* Comp)
{
	if (USpatialSenseProxy* Existing = FindProxy(Comp))
	{
		return Existing;
	}

	USpatialSenseProxy* Proxy = NewObject<USpatialSenseProxy>(this);
	Proxy->Initialize(Comp, this);
	Proxies.Add(TWeakObjectPtr<verse::component>(Comp), Proxy);
	return Proxy;
}

bool USpatialSenseProxyRegistry::RegisterEmitter(verse::component* Emitter)
{
	UWorld* World = GetWorld();
	UAIPerceptionSpatialRegistry* Spatial = World ? World->GetSubsystem<UAIPerceptionSpatialRegistry>() : nullptr;
	if (!Emitter || !Spatial)
	{
		return false;
	}

	USpatialSenseProxy* Proxy = GetOrCreateProxy(Emitter);
	// Radius 0: the geometry comes from the region. Filed under the component's class, which is what detectors match.
	const bool bRegistered = Spatial->RegisterEmitter(FPerceptionTarget::Make(Proxy), /*Radius*/ 0.f, Emitter->GetClass());
	DropProxyIfUnused(Emitter, Spatial);
	return bRegistered;
}

void USpatialSenseProxyRegistry::DropProxyIfUnused(verse::component* Comp, const UAIPerceptionSpatialRegistry* Spatial)
{
	// Minted before registering, so a refused registration must not leave one rooted for nothing.
	USpatialSenseProxy* Proxy = FindProxy(Comp);
	if (Proxy && Spatial && !Spatial->IsRegistered(FPerceptionTarget::Make(Proxy)))
	{
		Proxies.Remove(TWeakObjectPtr<verse::component>(Comp));
	}
}

void USpatialSenseProxyRegistry::UnregisterEmitter(verse::component* Emitter)
{
	USpatialSenseProxy* Proxy = FindProxy(Emitter);
	UWorld* World = GetWorld();
	UAIPerceptionSpatialRegistry* Spatial = World ? World->GetSubsystem<UAIPerceptionSpatialRegistry>() : nullptr;
	if (!Proxy || !Spatial)
	{
		return;
	}

	const FPerceptionTarget Target = FPerceptionTarget::Make(Proxy);
	Spatial->UnregisterEmitter(Target);
	// One proxy serves both roles, so dropping it while the other role's row lives strands that row.
	if (!Spatial->IsRegistered(Target))
	{
		Proxies.Remove(TWeakObjectPtr<verse::component>(Emitter));
	}
}

bool USpatialSenseProxyRegistry::RegisterDetector(verse::component* Detector, UClass* EmitterType)
{
	UWorld* World = GetWorld();
	UAIPerceptionSpatialRegistry* Spatial = World ? World->GetSubsystem<UAIPerceptionSpatialRegistry>() : nullptr;
	if (!Detector || !EmitterType || !Spatial)
	{
		return false;
	}

	USpatialSenseProxy* Proxy = GetOrCreateProxy(Detector);
	// Swept: a Verse detector carries residency. An engine sense passes false, having no continuous phase.
	const bool bRegistered = Spatial->RegisterDetector(FPerceptionTarget::Make(Proxy), EmitterType, /*Radius*/ 0.f, /*bSwept*/ true);
	DropProxyIfUnused(Detector, Spatial);
	return bRegistered;
}

void USpatialSenseProxyRegistry::UnregisterDetector(verse::component* Detector)
{
	USpatialSenseProxy* Proxy = FindProxy(Detector);
	UWorld* World = GetWorld();
	UAIPerceptionSpatialRegistry* Spatial = World ? World->GetSubsystem<UAIPerceptionSpatialRegistry>() : nullptr;
	if (!Proxy || !Spatial)
	{
		return;
	}

	const FPerceptionTarget Target = FPerceptionTarget::Make(Proxy);
	Spatial->UnregisterDetector(Target);
	if (!Spatial->IsRegistered(Target))
	{
		Proxies.Remove(TWeakObjectPtr<verse::component>(Detector));
	}

	// The broadphase drops the detector's overlaps without an Inactive each. Hearing records its own reset.
	if (!Detector->IsA<verse::hearing_detector_component>())
	{
		UE::VersePerception::Trace::OutputDetectionsReset(Detector);
	}
}

void USpatialSenseProxyRegistry::TargetsToComponents(const TArray<FPerceptionTarget>& Targets, TArray<TNonNullPtr<verse::component>>& OutComponents) const
{
	OutComponents.Reset();
	OutComponents.Reserve(Targets.Num());
	for (const FPerceptionTarget& Target : Targets)
	{
		const USpatialSenseProxy* Proxy = Cast<USpatialSenseProxy>(Target.GetObject());
		if (verse::component* Comp = Proxy ? Proxy->GetComponent() : nullptr)
		{
			OutComponents.Add(Comp);
		}
	}
}

void USpatialSenseProxyRegistry::QueryDetectorOverlaps(verse::component* Emitter, TArray<TNonNullPtr<verse::component>>& OutDetectors)
{
	OutDetectors.Reset();

	const UWorld* World = GetWorld();
	UAIPerceptionSpatialRegistry* Spatial = World ? World->GetSubsystem<UAIPerceptionSpatialRegistry>() : nullptr;
	if (!Spatial || !Emitter)
	{
		return;
	}

	// A pulse is its own pass: it neither inherits containment answers nor leaves its own behind.
	ResetContainmentCache();
	ON_SCOPE_EXIT{ ResetContainmentCache(); };

	// Emission does not need enrolment; an unregistered emitter borrows one reusable proxy.
	USpatialSenseProxy* Proxy = FindProxy(Emitter);
	if (!Proxy)
	{
		if (!QueryProxy)
		{
			QueryProxy = NewObject<USpatialSenseProxy>(this);
		}
		QueryProxy->Initialize(Emitter, this);
		Proxy = QueryProxy;
	}
	if (!Proxy)
	{
		return;
	}

	// The emitter's own class is what detectors match, so an unregistered pulse still pairs right.
	TArray<FPerceptionTarget> Targets;
	Spatial->QueryDetectorsForEmitter(FPerceptionTarget::Make(Proxy), /*Radius*/ 0.f, Emitter->GetClass(), Targets);
	TargetsToComponents(Targets, OutDetectors);
}

void USpatialSenseProxyRegistry::QueryDetectorsInRadius(
	const FVector3f& Point,
	float Radius,
	const UClass* EmitterClass,
	const FObjectKey& Scope,
	TArray<TNonNullPtr<verse::component>>& OutDetectors) const
{
	OutDetectors.Reset();

	const UWorld* World = GetWorld();
	UAIPerceptionSpatialRegistry* Spatial = World ? World->GetSubsystem<UAIPerceptionSpatialRegistry>() : nullptr;
	if (!Spatial)
	{
		return;
	}

	// As in QueryDetectorOverlaps: a pulse is its own pass, inheriting and leaving no containment answers.
	ResetContainmentCache();
	ON_SCOPE_EXIT{ ResetContainmentCache(); };

	TArray<FPerceptionTarget> Targets;
	Spatial->QueryDetectorsInRadius(Point, Radius, EmitterClass, Scope, Targets);
	TargetsToComponents(Targets, OutDetectors);
}

void USpatialSenseProxyRegistry::GetDetectorOverlaps(verse::component* Detector, TArray<TNonNullPtr<verse::component>>& OutEmitters) const
{
	OutEmitters.Reset();

	const UWorld* World = GetWorld();
	UAIPerceptionSpatialRegistry* Spatial = World ? World->GetSubsystem<UAIPerceptionSpatialRegistry>() : nullptr;
	USpatialSenseProxy* Proxy = FindProxy(Detector);
	if (!Spatial || !Proxy)
	{
		return;
	}

	TArray<FPerceptionTarget> Targets;
	Spatial->GetDetectorOverlappingEmitters(FPerceptionTarget::Make(Proxy), Targets);
	TargetsToComponents(Targets, OutEmitters);
}

int32 USpatialSenseProxyRegistry::GetDetectorOverlapCount(verse::component* Detector) const
{
	const UWorld* World = GetWorld();
	UAIPerceptionSpatialRegistry* Spatial = World ? World->GetSubsystem<UAIPerceptionSpatialRegistry>() : nullptr;
	USpatialSenseProxy* Proxy = FindProxy(Detector);
	return (Spatial && Proxy) ? Spatial->GetDetectorOverlapCount(FPerceptionTarget::Make(Proxy)) : 0;
}

void USpatialSenseProxyRegistry::InvalidateContainmentCache() const
{
	ResetContainmentCache();
}

void USpatialSenseProxyRegistry::ResetContainmentCache() const
{
	PointContainerCache.Reset();
	bFlushedThisGeneration = false;
}

void USpatialSenseProxyRegistry::ForceRefreshAndSweep() const
{
	// Cleared either side: the engine tick sweep enters from AIModule and cannot clear it itself.
	ResetContainmentCache();
	ON_SCOPE_EXIT{ ResetContainmentCache(); };

	const UWorld* World = GetWorld();
	if (UAIPerceptionSpatialRegistry* Spatial = World ? World->GetSubsystem<UAIPerceptionSpatialRegistry>() : nullptr)
	{
		Spatial->RefreshAndSweep();
	}
}

bool USpatialSenseProxyRegistry::IsPointContainedBy(
	TNotNull<verse::entity*> Entity,
	const FVector3f& Point,
	ECollisionChannel RegionObjectType) const
{
	const UWorld* World = GetWorld();
	if (!World)
	{
		return false;
	}

	// Frame-scoped: geometry is rebuilt every tick, so a previous frame describes moved positions.
	const uint64 ThisFrame = GFrameCounter;
	if (CacheFrame != ThisFrame)
	{
		ResetContainmentCache();
		CacheFrame = ThisFrame;
	}

	// Anything cached before this object type was added to the query cannot include its bodies.
	const int64 RegionObjectTypeBit = static_cast<int64>(ECC_TO_BITFIELD(RegionObjectType));
	if ((RegionObjectTypeMask & RegionObjectTypeBit) == 0)
	{
		RegionObjectTypeMask |= RegionObjectTypeBit;
		++ContainmentEpoch;
		ResetContainmentCache();
	}

	// Resolved before the lookup, because it is half the key.
	// Looked up rather than GetForEntity, which creates a scene: this runs mid-sweep and must not add components.
	verse::simulation_entity* SceneSim = ASimulationEntity::GetSimulationEntity(Entity);
	verse::physics_scene_component* Scene = SceneSim ? SceneSim->GetComponentByType<verse::physics_scene_component>() : nullptr;

	const TTuple<const verse::physics_scene_component*, FVector3f> CacheKey(Scene, Point);
	if (const TSet<verse::entity*>* Cached = PointContainerCache.Find(CacheKey))
	{
		return Cached->Contains(Entity);
	}

	TSet<verse::entity*>& Containers = PointContainerCache.Add(CacheKey);

	verse::FVersePhysicsScene* PhysicsScene = Scene ? Scene->GetPhysicsScene() : nullptr;
	if (!PhysicsScene)
	{
		return false;
	}
	
	// Flush once per generation: every answer cached in one generation must see the world in the same state, and each reset starts a new generation.
	if (!bFlushedThisGeneration)
	{
		UWorldExecutionSubsystem::FlushPhysicsTransforms(World);
		bFlushedThisGeneration = true;
	}

	FCollisionObjectQueryParams ObjectParams;
	ObjectParams.SetObjectTypesToQuery(RegionObjectTypeMask);

	TArray<FOverlapResult> Hits;
	World->OverlapMultiByObjectType(
		Hits,
		FVector(Point),
		FQuat::Identity,
		ObjectParams,
		FCollisionShape::MakeSphere(0.f),
		FCollisionQueryParams(SCENE_QUERY_STAT(SpatialSenseContainment)));

	ICollisionQueryActorConvertor* QueryConvertor = PhysicsScene->GetQueryConvertor();
	Containers.Reserve(Hits.Num());
	for (const FOverlapResult& Hit : Hits)
	{
		if (verse::entity* HitEntity = verse::ResolveOverlapTargetEntity(Hit, QueryConvertor))
		{
			Containers.Add(HitEntity);
		}
	}
	return Containers.Contains(Entity);
}
