// Copyright Epic Games, Inc. All Rights Reserved.
#include "Physics/VersePhysicsScene.h"

#include "Chaos/PhysicsObjectInterface.h"
#include "Chaos/Sphere.h"
#include "CollisionShape.h"
#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Engine/HitResult.h"
#include "Engine/OverlapResult.h"
#include "Engine/World.h"
#include "Entity.h"
#include "ExecutionEngine.h"
#include "PBDRigidsSolver.h"
#include "PhysicsEngine/PhysicsObjectExternalInterface.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "Collision/CollisionChannel.h"
#include "Collision/CollisionQuery.h"
#include "Collision/CollisionVolume.h"
#include "MeshEntityComponent.h"
#include "Physics/VerseRigidBody.h"

#include "Chaos/ChaosDebugDraw.h"
#include "Chaos/DebugDrawQueue.h"

bool bPhysicsSceneDebugDrawTraces = false;
FAutoConsoleVariableRef CVarPhysicsSceneDebugDrawTraces(TEXT("Verse.DebugDraw.ShowSceneTraces"), bPhysicsSceneDebugDrawTraces, TEXT("Enable/Disable debug draw of scene traces."));

bool bPhysicsSceneDebugDrawOverlaps = false;
FAutoConsoleVariableRef CVarPhysicsSceneDebugDrawOverlaps(TEXT("Verse.DebugDraw.ShowSceneOverlaps"), bPhysicsSceneDebugDrawOverlaps, TEXT("Enable/Disable debug draw of scene overlaps."));


void DebugDrawLineTraceResults(const FVector3d& Start, const FVector3d& Delta, const TArrayView<FHitResult>& Hits, const FColor& Color)
{
#if CHAOS_DEBUG_DRAW
	if (!bPhysicsSceneDebugDrawTraces)
	{
		return;
	}

	const FVector3d End = Start + Delta;

	if (Hits.Num() > 0)
	{
		Chaos::FDebugDrawQueue::GetInstance().DrawDebugLine(Start, Hits[0].Location, Color, false, 0.0f, 10, 1.0f);
		Chaos::FDebugDrawQueue::GetInstance().DrawDebugLine(Hits[0].Location, End, FColor::Red, false, 0.0f, 10, 1.0f);
	}
	else
	{
		Chaos::FDebugDrawQueue::GetInstance().DrawDebugLine(Start, End, Color, false, 0.0f, 10, 1.0f);
	}

	for (const FHitResult& Hit : Hits)
	{
		const FMatrix Axes = FRotationMatrix::MakeFromX(Hit.Normal);
		Chaos::FDebugDrawQueue::GetInstance().DrawDebugCircle(Hit.ImpactPoint, 10.0, 8, FColor::Red, false, 0.0f, 10, 1.0f, Axes.GetUnitAxis(EAxis::Y), Axes.GetUnitAxis(EAxis::Z), false);
		Chaos::FDebugDrawQueue::GetInstance().DrawDebugLine(Hit.ImpactPoint, Hit.ImpactPoint + 10.0 * Hit.ImpactNormal, FColor::Black, false, 0.0f, 10, 1.0f);
		Chaos::FDebugDrawQueue::GetInstance().DrawDebugLine(Hit.ImpactPoint, Hit.ImpactPoint + 10.0 * Hit.Normal, FColor::Red, false, 0.0f, 10, 1.0f);
	}
#endif
}

void DebugDrawTraceResults(const Chaos::FImplicitObjectPtr& Shape, const FTransform3d& ShapeTransform, const FVector4d& TraceVector, const TArrayView<FHitResult>& Hits)
{
#if CHAOS_DEBUG_DRAW
	if (!bPhysicsSceneDebugDrawTraces)
	{
		return;
	}

	DebugDrawLineTraceResults(ShapeTransform.GetTranslation(), TraceVector, Hits, FColor::Green);

	if (Shape.IsValid())
	{
		for (const FHitResult& Hit : Hits)
		{
			Chaos::DebugDraw::DrawShape(Chaos::FRigidTransform3(Hit.Location, ShapeTransform.GetRotation()), Shape, nullptr, FColor::Red, 0.0f);
		}
	}
#endif
}

void DebugDrawOverlapResults(const Chaos::FImplicitObjectPtr& Shape, const FTransform3d& ShapeTransform, const TArrayView<FOverlapResult>& Hits)
{
#if CHAOS_DEBUG_DRAW
	if (!bPhysicsSceneDebugDrawOverlaps)
	{
		return;
	}

	FColor QueryShapeColor = (Hits.IsEmpty()) ? FColor::Black : FColor::Cyan;
	FColor HitShapeColor = FColor::Red;

	if (Shape.IsValid())
	{
		Chaos::DebugDraw::DrawShape(ShapeTransform, Shape, nullptr, QueryShapeColor, 0.0f);
	}

	for (const FOverlapResult& Hit : Hits)
	{
		if (Hit.PhysicsObject != nullptr)
		{
			FLockedReadPhysicsObjectExternalInterface Interface = FPhysicsObjectExternalInterface::LockRead({ &Hit.PhysicsObject, 1 });
			Chaos::FImplicitObjectPtr HitShape = Interface->GetGeometry(Hit.PhysicsObject);
			Chaos::FRigidTransform3 HitShapeTransform = Interface->GetTransform(Hit.PhysicsObject);
			Chaos::DebugDraw::DrawShape(HitShapeTransform, HitShape, nullptr, HitShapeColor, 0.0f);
		}
	}
#endif
}

void verse::AddIgnoreActorsToQueryParamsFromShapes(const TArrayView<Chaos::FShapeInstanceProxy*>& Shapes, FCollisionQueryParams& InOutParams)
{
	TSet<uint32> ActorsToExclude;
	for (uint32 ActorID : InOutParams.GetIgnoredSourceObjects())
	{
		ActorsToExclude.Add(ActorID);
	}

	// All actors pointed to by shapes should be ignored (This deals with welded Actors)
	for (Chaos::FShapeInstanceProxy* Shape : Shapes)
	{
		const Chaos::Filter::FInstanceData FilterInstanceData = ChaosInterface::GetFilterInstanceData(*Shape);
		uint32 ShapeActorID = FilterInstanceData.GetOwnerId();
		ActorsToExclude.Add(ShapeActorID);
	}

	InOutParams.ClearIgnoredSourceObjects();
	for (uint32 ActorID : ActorsToExclude)
	{
		InOutParams.AddIgnoredActor(ActorID);
	}
}

namespace verse
{
	void FVersePhysicsScene::AddReferencedObjects(UObject* InOwner, FReferenceCollector& Collector)
	{
		Collector.AddReferencedObject(TraceLinePoint);
		Collector.AddReferencedObjects(DummyVolumes);

		for (const FVerseRigidBodySharedPtr& RigidBody : RigidBodies)
		{
			if (!RigidBody)
			{
				continue;
			}
			RigidBody->AddReferencedObjects(InOwner, Collector);
		}
	}

	FVersePhysicsScene::FVersePhysicsScene(UWorld* InWorld)
		: World(InWorld)
		, QueryConvertor(nullptr)
	{
		TraceLinePoint = NewObject<collision_point>();
	}

	FVersePhysicsScene::~FVersePhysicsScene()
	{
		// Check scene was shut down before destroy
		check(RigidBodies.IsEmpty());
		check(DynamicRigidBodies.IsEmpty());
		check(ValidProxies.IsEmpty());
		check(!PostPhysicsTickHandle.IsValid());
	}

	void FVersePhysicsScene::OnAddedToScene()
	{
		check(!PostPhysicsTickHandle.IsValid());
		check(RigidBodies.IsEmpty());
		check(DynamicRigidBodies.IsEmpty());
		check(ValidProxies.IsEmpty());

		if (FPhysScene* PhysicsScene = GetFPhysScene())
		{
			PostPhysicsTickHandle = PhysicsScene->OnPhysScenePostTick.AddSP(this, &FVersePhysicsScene::OnPostPhysicsTick);

			// Listen to collision events
			Chaos::FEventManager* EventManager = PhysicsScene->GetSolver()->GetEventManager();
			EventManager->RegisterHandler<Chaos::FCollisionEventData>(Chaos::EEventType::Collision, this, &FVersePhysicsScene::OnCollision);
		}
	}

	void FVersePhysicsScene::OnRemovingFromScene()
	{
		// Remove all bodies from the scene.
		// NOTE: We should really be removing all bodies from the scene before destroying
		// the scene, but entity destroy order is not guaranteed in scene teardown on the client via replication. 
		OnTearDownForReInstantiation();

		if (FPhysScene* PhysicsScene = GetFPhysScene())
		{
			// Stop listening to collision events
			Chaos::FEventManager* EventManager = PhysicsScene->GetSolver()->GetEventManager();
			EventManager->UnregisterHandler(Chaos::EEventType::Collision, this);

			// Unregister physics scene callback
			if (PostPhysicsTickHandle.IsValid())
			{
				PhysicsScene->OnPhysScenePostTick.Remove(PostPhysicsTickHandle);
				PostPhysicsTickHandle.Reset();
			}
		}

		check(!PostPhysicsTickHandle.IsValid());
		check(RigidBodies.IsEmpty());
		check(DynamicRigidBodies.IsEmpty());
		check(ValidProxies.IsEmpty());
		check(BodiesWithPriorContacts.IsEmpty());
		check(ProxyToBody.IsEmpty());
	}

	void FVersePhysicsScene::OnTearDownForReInstantiation()
	{
		// World teardown/reinstance does not guarantee order so FVersePhysicsScene may get torn down
		// before any/all bodies that are registered with it, which would leave them in an invalid state.
		// Forcibly unregister all the bodies - they should get re-registered when they are reinstanced.
		// TODO: Do we need to transfer state from the old bodies to the new? E.g., should body velocity
		// be maintained over reinstantiation? If so we will need to save and restore body state.
		for (FVerseRigidBodySharedPtr& RigidBody : RigidBodies)
		{
			if (!RigidBody)
			{
				continue;
			}
			RigidBody->RemoveFromScene();
		}
		RigidBodies.Reset();
		DynamicRigidBodies.Reset();
		ValidProxies.Reset();
		BodiesWithPriorContacts.Reset();
		ProxyToBody.Reset();
		LastProcessedCollisionTime = -1.0;
	}

	FPhysScene* FVersePhysicsScene::GetFPhysScene()
	{
		if (World != nullptr)
		{
			return World->GetPhysicsScene();
		}
		return nullptr;
	}

	void FVersePhysicsScene::SetQueryConvertor(ICollisionQueryActorConvertor* InQueryConvertor)
	{
		QueryConvertor = InQueryConvertor;
	}

	void FVersePhysicsScene::AddRigidBody(const FVerseRigidBodySharedPtr& InRigidBody, const FTransform& InTransform)
	{
		if (!InRigidBody)
		{
			return;
		}
		bool bWasInSet = false;
		RigidBodies.Add(InRigidBody, &bWasInSet);
		if (!bWasInSet)
		{
			if (InRigidBody->GetBodyInstance().bSimulatePhysics)
			{
				DynamicRigidBodies.Add(InRigidBody);
			}
			InRigidBody->AddToScene(this, InTransform);
		}
	}

	void FVersePhysicsScene::RemoveRigidBody(const FVerseRigidBodySharedPtr& InRigidBody)
	{
		if (!InRigidBody)
		{
			return;
		}
		if (RigidBodies.Remove(InRigidBody))
		{
			if (InRigidBody->GetBodyInstance().bSimulatePhysics)
			{
				DynamicRigidBodies.Remove(InRigidBody);
			}
			else
			{
				checkf(!DynamicRigidBodies.Contains(InRigidBody)
					, TEXT("RigidBody is no longer dynamic and wasn't remove from list which indicates"
					" an unhandled code path when making a body dynamic or not at runtime."));
			}
			BodiesWithPriorContacts.Remove(InRigidBody.Get());
			InRigidBody->RemoveFromScene();
		}
	}

	void FVersePhysicsScene::AddDynamicRigidBody(const FVerseRigidBodySharedPtr& InRigidBody)
	{
		checkf(RigidBodies.Contains(InRigidBody), TEXT("This method expects the body to already be registered in the list of all bodies"));
		checkf(InRigidBody.IsValid() && InRigidBody->GetIsDynamic(), TEXT("This method requires a valid rigid body set up as dynamic"));
		DynamicRigidBodies.Add(InRigidBody);
	}

	void FVersePhysicsScene::RemoveDynamicRigidBody(const FVerseRigidBodySharedPtr& InRigidBody)
	{
		checkf(RigidBodies.Contains(InRigidBody), TEXT("This method expects the body to already be registered in the list of all bodies"));
		checkf(InRigidBody.IsValid() && !InRigidBody->GetIsDynamic(), TEXT("This method requires a valid rigid body set up as non-dynamic"));
		DynamicRigidBodies.Remove(InRigidBody);
	}

	collision_volume_internal* FVersePhysicsScene::GetDummyVolume(int Index)
	{
		// HACK: Until we have verse volumes for every shape in the body.
		// We need to return a different volume for each collision shape on the body
		// but we don't care if they get reused between bodies. All that matters is
		// that the combination of component+dummybody is unique (so that the
		// overlap_hit hash and equality work in TSet)
		Index = FMath::Max(0, Index);
		if (Index >= DummyVolumes.Num())
		{
			DummyVolumes.SetNum(Index + 1);
		}
		if (!IsValid(DummyVolumes[Index]))
		{
			DummyVolumes[Index] = NewObject<collision_volume_internal>();
		}
		return DummyVolumes[Index];
	}

	void FVersePhysicsScene::OnPostPhysicsTick(FChaosScene* PhysicsScene)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FVersePhysicsScene::OnPostPhysicsTick);
		// TODO: Optimize physics data retrieval
		for (const FVerseRigidBodySharedPtr& RigidBody : DynamicRigidBodies)
		{
			if (!RigidBody)
			{
				continue;
			}
			RigidBody->OnPostPhysicsTick();
		}
	}

	void FVersePhysicsScene::OnCollision(const Chaos::FCollisionEventData& CollisionEventData)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FVersePhysicsScene::OnCollision);

		// FVersePhysicsScene::OnCollision called per GT tick. 
		// 
		// If GT ticks more than PT: Only the first call after a PT tick has data. Further calls have 
		// FCollisionEventData with data emptied out. LastProcessedCollisionTime skips those so we 
		// don't see "no data" and incorrectly conclude "collisions have stopped -> fire collision exit events!" 
		// 
		// If PT ticks more than GT: FCollisionEventData has every PT step's data since the last call, merged. 
		// A PT contact that starts and stops within a GT tick collapses to one enter. Acceptable since GT normally 
		// ticks more than PT and this'll be fixed when StateStream is implemented; GT and PT then run fixed tick. 
		// 
		// Note: If you observe CollisionTime alternating between a rising value and a constant one, Chaos
		// rotates two update objects and only one is still being written (FDoubleBuffer); Gets filtered out by 
		// LastProcessedCollisionTime. You can observe this via static_cast<const void*>(&CollisionEventData)
		const Chaos::FReal CollisionTime = CollisionEventData.CollisionData.TimeCreated;
		if (CollisionTime <= LastProcessedCollisionTime)
		{
			return;
		}
		LastProcessedCollisionTime = CollisionTime;

		// Bodies involved in this frame's collisions, derived from Chaos's existing
		// proxy-to-indices map. This is O(num colliding proxies), not O(num scene bodies).
		const TMap<IPhysicsProxyBase*, TArray<int32>>& ProxyToIndices =
			CollisionEventData.PhysicsProxyToCollisionIndices.PhysicsProxyToIndicesMap;

		TSet<FVerseRigidBody*> InvolvedBodies;
		InvolvedBodies.Reserve(ProxyToIndices.Num());
		for (const TPair<IPhysicsProxyBase*, TArray<int32>>& Pair : ProxyToIndices)
		{
			if (FVerseRigidBody* Body = ProxyToBody.FindRef(Pair.Key))
			{
				InvolvedBodies.Add(Body);
			}
		}

		// Take ownership of last frame's prior-contact set; handlers re-add themselves
		// via NotifyBodyHadContactThisFrame() if they still have tracking state to drain.
		TSet<FVerseRigidBody*> PreviousPriorContacts = MoveTemp(BodiesWithPriorContacts);
		BodiesWithPriorContacts.Reset();
		BodiesWithPriorContacts.Reserve(InvolvedBodies.Num());

		// Dispatch only to (currently involved) ∪ (had prior contacts last frame). Bodies
		// in neither set have nothing to enter, continue, or exit and are skipped entirely.
		// Sleeping bodies stay in PreviousPriorContacts because their handler kept its
		// PreviousCollisions populated and re-notified the scene last frame.
		for (FVerseRigidBody* Body : InvolvedBodies)
		{
			Body->OnCollision(CollisionEventData);
		}
		for (FVerseRigidBody* Body : PreviousPriorContacts)
		{
			if (!InvolvedBodies.Contains(Body))
			{
				Body->OnCollision(CollisionEventData);
			}
		}
	}

	void FVersePhysicsScene::NotifyBodyHadContactThisFrame(FVerseRigidBody* InBody)
	{
		if (InBody != nullptr)
		{
			BodiesWithPriorContacts.Add(InBody);
		}
	}

	bool FVersePhysicsScene::IsValidProxy(const IPhysicsProxyBase* InProxy) const
	{
		return (InProxy != nullptr) && ValidProxies.Contains(InProxy) && !InProxy->GetMarkedDeleted();
	}

	void FVersePhysicsScene::RegisterProxy(const IPhysicsProxyBase* InProxy, FVerseRigidBody* InOwningBody)
	{
		bool bWasInSet = false;
		ValidProxies.Add(InProxy, &bWasInSet);

		ensureMsgf(!bWasInSet, TEXT("FVersePhysicsScene::RegisterProxy: duplicate call with same proxy"));

		if (InOwningBody != nullptr)
		{
			ProxyToBody.Add(InProxy, InOwningBody);
		}
	}

	void FVersePhysicsScene::UnregisterProxy(const IPhysicsProxyBase* InProxy)
	{
		ValidProxies.Remove(InProxy);
		ProxyToBody.Remove(InProxy);
	}

	void FVersePhysicsScene::OverlapRigidBodyInternal(
		FVerseRigidBody* InRigidBody, const FTransform3d& InQueryTransform, const FTransform3d& InOwnerTransform,
		const TFunctionRef<void(const FOverlapResult& Hit, int32 SourceShapeIndex)>& InResultVisitor)
	{
		using namespace Chaos;
		// TODO: Use ImplicitObject and go straight to Chaos query API

		if ((World == nullptr) || (InRigidBody == nullptr) || (InRigidBody->GetOwner() == nullptr))
		{
			return;
		}

		// A body with collision disabled still exists so that it can be simulated, but its shapes take part in no
		// queries
		if (InRigidBody->GetCollisionEnabled() == ECollisionEnabled::NoCollision)
		{
			return;
		}

		// Flush pending scene-graph transform pushes so the query sees moves made earlier this frame
		UWorldExecutionSubsystem::FlushPhysicsTransforms(World);

		// Get the physics objects from the rigid body
		TArray<Chaos::FPhysicsObjectHandle> PhysicsObjects = InRigidBody->GetAllPhysicsObjects();
		FLockedReadPhysicsObjectExternalInterface Interface = FPhysicsObjectExternalInterface::LockRead(PhysicsObjects);

		// For geometry collections we want to make sure we don't account for disabled particles since that means their parent cluster still hasn't released them yet.
		// This should be safe for non-geometry collections and not filter out anything.
		PhysicsObjects = PhysicsObjects.FilterByPredicate(
			[&Interface](Chaos::FPhysicsObject* Object)
			{
				return !Interface->AreAllDisabled({ &Object, 1 });
			});

		if (PhysicsObjects.IsEmpty())
		{
			return;
		}

		// TODO: we need to get the trace channel and responses per shape when supported
		const ECollisionChannel TraceChannel = InRigidBody->GetCollisionChannel();
		FCollisionQueryParams QueryParams;
		QueryParams.bFindInitialOverlaps = true;
		QueryParams.bIgnoreBlocks = false;
		QueryParams.bIgnoreTouches = false;
		QueryParams.bTraceComplex = false;
		QueryParams.bReturnPhysicalMaterial = true;
		QueryParams.IgnoreMask = 0;
		QueryParams.TraceTag = NAME_None;

		FCollisionResponseParams ResponseParams = InRigidBody->GetCollisionResponseToChannels();

		FCollisionObjectQueryParams ObjectParams = FCollisionObjectQueryParams::DefaultObjectQueryParam;

		// Assume objects in the same component are not intended to be swept against each other
		// (If you want that behaviour, sweep each object separately)
		AddIgnoreActorsToQueryParamsFromShapes(Interface->GetAllThreadShapes(PhysicsObjects), QueryParams);

		const FTransform ComponentToQuery = InQueryTransform;
		FTransform WorldToComponent = InOwnerTransform;
		WorldToComponent.SetScale3D(FVector::One());
		WorldToComponent = WorldToComponent.Inverse();

		int SourceDummyShapeIndex = -1;
		TArray<FOverlapResult> Hits;
		for (Chaos::FPhysicsObjectHandle PhysicsObject : PhysicsObjects)
		{
			TArray<Chaos::FShapeInstanceProxy*> Shapes = Interface->GetAllThreadShapes({ &PhysicsObject, 1 });

			const FTransform ObjectToWorld = Interface->GetTransform(PhysicsObject);
			const FTransform ObjectToQuery = ComponentToQuery * WorldToComponent * ObjectToWorld;

			for (Chaos::FShapeInstanceProxy* Shape : Shapes)
			{
				++SourceDummyShapeIndex;

				if (!Shape->GetQueryEnabled())
				{
					continue;
				}

				FPhysicsShapeHandle ShapeRef{ Shape, nullptr };
				FPhysicsGeometryCollection GeomCollection = FPhysicsInterface::GetGeometryCollection(ShapeRef);
				if (!ShapeRef.GetGeometry().IsConvex())
				{
					continue;	//we skip complex shapes - should this respect ComplexAsSimple?
				}

				Hits.Reset();
				FPhysicsInterface::GeomOverlapMulti(World, GeomCollection, ObjectToQuery.GetLocation(), ObjectToQuery.GetRotation(), Hits, TraceChannel, QueryParams, ResponseParams, ObjectParams);

				DebugDrawOverlapResults(Interface->GetGeometry(PhysicsObjects[0]), ObjectToQuery, Hits);

				for (const FOverlapResult& Hit : Hits)
				{
					InResultVisitor(Hit, SourceDummyShapeIndex);
				}
			}
		}

	}

	void FVersePhysicsScene::OverlapRigidBody(
		FVerseRigidBody* InRigidBody, const FTransform3d& InQueryTransform, const FTransform3d& InOwnerTransform,
		const FOverlapHitFunctorRef& InOutHitCollector)
	{
		OverlapRigidBodyInternal(InRigidBody, InQueryTransform, InOwnerTransform,
			[this, InRigidBody, &InQueryTransform, &InOutHitCollector](const FOverlapResult& Hit, int32 SourceShapeIndex)
			{
				// TODO: This should be the child entity that owns the Shape.
				// Currently we do not support welding so it will always be the rigid body entity.
				// Null source mesh_part: the query geometry is a whole mesh_component. The owner is
				// not cast to mesh_component, since a body may be owned by a non-mesh component.
				for (overlap_hit& OverlapHit : FromFOverlapResult(Hit, InRigidBody->GetOwner(), nullptr, InQueryTransform, QueryConvertor))
				{
					if (OverlapHit.TargetComponent.IsInitialized())
					{
						// TODO: fix when we have verse volumes per collision shape
						//
						// Unconditional: the converter always supplies a shared placeholder, so a
						// guard on TargetVolume being unset would never fire and this per-shape-index
						// pooling - what makes component+volume unique for overlap_hit's equality -
						// would never apply.
						OverlapHit.SourceVolume = GetDummyVolume(SourceShapeIndex);
						OverlapHit.TargetVolume = GetDummyVolume(Hit.GetItemIndex());

						InOutHitCollector(OverlapHit);
					}
				}
			});
	}

	void FVersePhysicsScene::EntityOverlapRigidBody(
		FVerseRigidBody* InRigidBody, const FTransform3d& InQueryTransform, const FTransform3d& InOwnerTransform,
		const FEntityHitFunctorRef& InOutEntityCollector)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FVersePhysicsScene::EntityOverlapRigidBody);

		OverlapRigidBodyInternal(InRigidBody, InQueryTransform, InOwnerTransform,
			[this, &InOutEntityCollector](const FOverlapResult& Hit, int32 /*SourceShapeIndex*/)
			{
				// No dummy volumes: those exist only to keep overlap_hit's equality unique, and no hit is built here.
				if (entity* TargetEntity = ResolveOverlapTargetEntity(Hit, QueryConvertor))
				{
					InOutEntityCollector(TargetEntity);
				}
			});
	}

	void FVersePhysicsScene::TraceRigidBody(
		FVerseRigidBody* InRigidBody, const FTransform3d& InQueryTransform, const FVector3d& InQueryTraceDelta, const FTransform3d& InOwnerTransform,
		const FSweepHitFunctorRef& InOutHitCollector)
	{
		if ((World == nullptr) || (InRigidBody == nullptr) || (InRigidBody->GetOwner() == nullptr))
		{
			return;
		}

		// A body with collision disabled still exists so that it can be simulated, but its shapes take part in no
		// queries
		if (InRigidBody->GetCollisionEnabled() == ECollisionEnabled::NoCollision)
		{
			return;
		}

		// Flush pending scene-graph transform pushes so the query sees moves made earlier this frame
		UWorldExecutionSubsystem::FlushPhysicsTransforms(World);

		// TODO: we need to get the trace channel and responses per shape when supported
		const ECollisionChannel TraceChannel = InRigidBody->GetCollisionChannel();
		FCollisionQueryParams QueryParams;
		QueryParams.bFindInitialOverlaps = true;
		QueryParams.bIgnoreBlocks = false;
		QueryParams.bIgnoreTouches = false;
		QueryParams.bTraceComplex = false;
		QueryParams.bReturnPhysicalMaterial = true;
		QueryParams.IgnoreMask = 0;
		QueryParams.TraceTag = NAME_None;

		FCollisionResponseParams ResponseParams = InRigidBody->GetCollisionResponseToChannels();

		TArray<Chaos::FPhysicsObject*> PhysicsObjects = InRigidBody->GetAllPhysicsObjects();
		FLockedReadPhysicsObjectExternalInterface Interface = FPhysicsObjectExternalInterface::LockRead(PhysicsObjects);

		// For geometry collections we want to make sure we don't account for disabled particles since that means their parent cluster still hasn't released them yet.
		// This should be safe for non-geometry collections and not filter out anything.
		PhysicsObjects = PhysicsObjects.FilterByPredicate(
			[&Interface](Chaos::FPhysicsObject* Object)
			{
				return !Interface->AreAllDisabled({ &Object, 1 });
			}
		);

		if (PhysicsObjects.IsEmpty())
		{
			return;
		}

		// Assume objects in the same component are not intended to be swept against each other
		// (If you want that behaviour, sweep each objects separately)
		AddIgnoreActorsToQueryParamsFromShapes(Interface->GetAllThreadShapes(PhysicsObjects), QueryParams);

		const FTransform ComponentToQuery = InQueryTransform;
		FTransform WorldToComponent = InOwnerTransform;
		WorldToComponent.SetScale3D(FVector::One());
		WorldToComponent = WorldToComponent.Inverse();

		int SourceDummyShapeIndex = -1;
		TArray<FHitResult> AllHits;
		TArray<FHitResult> Hits;
		for (Chaos::FPhysicsObjectHandle PhysicsObject : PhysicsObjects)
		{
			TArray<Chaos::FShapeInstanceProxy*> Shapes = Interface->GetAllThreadShapes({ &PhysicsObject, 1 });

			const FTransform ObjectToWorld = Interface->GetTransform(PhysicsObject);
			const FTransform ObjectToQuery = ComponentToQuery * WorldToComponent * ObjectToWorld;

			for (Chaos::FShapeInstanceProxy* Shape : Shapes)
			{
				++SourceDummyShapeIndex;

				if (!Shape->GetQueryEnabled())
				{
					continue;
				}

				FPhysicsShapeHandle ShapeHandle{ Shape, nullptr };

				check(ShapeHandle.IsValid());
				ECollisionShapeType ShapeType = FPhysicsInterface::GetShapeType(ShapeHandle);

				//We skip complex shapes. Should this respect complex as simple?
				if (!ShapeHandle.GetGeometry().IsConvex())
				{
					continue;
				}

				FPhysicsGeometryCollection GeomCollection = FPhysicsInterface::GetGeometryCollection(ShapeHandle);
				FPhysicsInterface::GeomSweepMulti(World, GeomCollection, ObjectToQuery.GetRotation(), Hits, ObjectToQuery.GetLocation(), ObjectToQuery.GetLocation() + InQueryTraceDelta, TraceChannel, QueryParams, ResponseParams.CollisionResponse);

				DebugDrawTraceResults(Interface->GetGeometry(PhysicsObjects[0]), ObjectToQuery, InQueryTraceDelta, Hits);

				AllHits.Append(MoveTemp(Hits));
				Hits.Reset();
			}
		}

		// Sort the hits by distance. Using stable sort so that initial overlaps are
		// sorted by shape order rather than something semi-random.
		AllHits.StableSort(
			[](const FHitResult& L, const FHitResult& R)
			{
				return L.Distance < R.Distance;
			});

		for (const FHitResult& Hit : AllHits)
		{
			// TODO: This should pass in the child entity that owns each Shape.
			// Currently we do not support welding so it will always be the rigid body entity.
			// Source mesh_part is deliberately null: the query geometry here is a whole
			// mesh_component, not one of its mesh_parts.
			// Owner passed as-is; see the note in OverlapRigidBody.
			for (sweep_hit& SweepHit : FromFHitResult(Hit, InRigidBody->GetOwner(), nullptr, InQueryTransform, QueryConvertor))
			{
				if (SweepHit.TargetComponent.IsInitialized())
				{
					// TODO: fix when we have verse volumes per collision shape
					SweepHit.SourceVolume = GetDummyVolume(SourceDummyShapeIndex);
					SweepHit.TargetVolume = GetDummyVolume(Hit.ElementIndex);

					InOutHitCollector(SweepHit);
				}
			}
		}
	}

	void FVersePhysicsScene::OverlapShape(
		const collision_volume* InShape, const FTransform3d& InShapeTransform,
		const FOverlapHitFunctorRef& InOutHitCollector)
	{
		using namespace Chaos;

		// TODO: Use ImplicitObject and go straight to Chaos query API
		if ((World == nullptr) || (InShape == nullptr))
		{
			return;
		}

		// Flush pending scene-graph transform pushes so the query sees moves made earlier this frame
		UWorldExecutionSubsystem::FlushPhysicsTransforms(World);

		ECollisionChannel QueryChannel = ECollisionChannel::ECC_Visibility;
		FCollisionQueryParams QueryParams = FCollisionQueryParams();
		FCollisionResponseParams QueryResponses = FCollisionResponseParams(ECR_Overlap);
		FCollisionShape QueryShape = InShape->GetFCollisionShape();
		FTransform3d QueryShapeTransform = InShape->GetLocalFTransform() * InShapeTransform;

		TArray<FOverlapResult> Hits;

		World->OverlapMultiByChannel(
			Hits,
			QueryShapeTransform.GetTranslation(),
			QueryShapeTransform.GetRotation(),
			QueryChannel,
			QueryShape,
			QueryParams,
			QueryResponses);

		DebugDrawOverlapResults(nullptr, QueryShapeTransform, MakeArrayView(Hits));

		for (const FOverlapResult& Hit : Hits)
		{
			for (overlap_hit& OverlapHit : FromFOverlapResult(Hit, nullptr, nullptr, InShapeTransform, QueryConvertor))
			{
				if (OverlapHit.TargetComponent.IsInitialized())
				{
					// TODO: fix when we have verse volumes per collision shape
					OverlapHit.SourceVolume = GetDummyVolume(0);
					OverlapHit.TargetVolume = GetDummyVolume(Hit.GetItemIndex());

					InOutHitCollector(OverlapHit);
				}
			}
		}
	}

	void FVersePhysicsScene::TraceShape(
		const collision_volume* InShape, const FTransform3d& InShapeTransform, const FVector3d& InTraceDelta,
		const FSweepHitFunctorRef& InOutHitCollector)
	{
		using namespace Chaos;

		// TODO: Use ImplicitObject and go straight to Chaos query API
		if (World == nullptr)
		{
			return;
		}

		// Flush pending scene-graph transform pushes so the query sees moves made earlier this frame
		UWorldExecutionSubsystem::FlushPhysicsTransforms(World);

		ECollisionChannel QueryChannel = ECollisionChannel::ECC_Visibility;
		FCollisionQueryParams QueryParams = FCollisionQueryParams();
		FCollisionResponseParams QueryResponses = FCollisionResponseParams(ECR_Overlap);
		FCollisionShape QueryShape = InShape->GetFCollisionShape();
		FTransform3d QueryShapeTransform = InShape->GetLocalFTransform() * InShapeTransform;

		TArray<FHitResult> Hits;

		World->SweepMultiByChannel(
			Hits, 
			QueryShapeTransform.GetTranslation(),
			QueryShapeTransform.GetTranslation() + InTraceDelta,
			QueryShapeTransform.GetRotation(),
			QueryChannel,
			QueryShape,
			QueryParams, 
			QueryResponses);

		DebugDrawTraceResults(nullptr, InShapeTransform, InTraceDelta, MakeArrayView(Hits));

		// NOTE: Hits are already sorted
		for (const FHitResult& Hit : Hits)
		{
			for (sweep_hit& SweepHit : FromFHitResult(Hit, nullptr, nullptr, InShapeTransform, QueryConvertor))
			{
				if (SweepHit.TargetComponent.IsInitialized())
				{
					// TODO: fix when we have verse volumes per collision shape
					SweepHit.SourceVolume = GetDummyVolume(0);
					SweepHit.TargetVolume = GetDummyVolume(Hit.ElementIndex);

					InOutHitCollector(SweepHit);
				}
			}
		}
	}

	void FVersePhysicsScene::TraceLine(
		const FVector3d InTraceStart, const FVector3d& InTraceDelta, 
		const FSweepHitFunctorRef& InOutHitCollector)
	{
		// TODO: Use ImplicitObject and go straight to Chaos query API
		if (World == nullptr)
		{
			return;
		}

		// Flush pending scene-graph transform pushes so the query sees moves made earlier this frame
		UWorldExecutionSubsystem::FlushPhysicsTransforms(World);

		ECollisionChannel QueryChannel = ECollisionChannel::ECC_Visibility;
		FCollisionQueryParams QueryParams = FCollisionQueryParams();
		FCollisionResponseParams QueryResponses = FCollisionResponseParams(ECR_Overlap);

		TArray<FHitResult> Hits;

		World->LineTraceMultiByChannel(
			Hits, 
			InTraceStart, 
			InTraceStart + InTraceDelta, 
			QueryChannel,
			QueryParams, 
			QueryResponses);

		DebugDrawLineTraceResults(InTraceStart, InTraceDelta, Hits, FColor::Green);

		// NOTE: Hits are already sorted
		for (const FHitResult& Hit : Hits)
		{
			for (sweep_hit& SweepHit : FromFHitResult(Hit, nullptr, nullptr, FTransform(InTraceStart), QueryConvertor))
			{
				if (SweepHit.TargetComponent.IsInitialized())
				{
					SweepHit.SourceVolume = TraceLinePoint;
					InOutHitCollector(SweepHit);
				}
			}
		}
	}
}
