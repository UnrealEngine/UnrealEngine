// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "Physics/VersePhysicsScene.h"

#include "Chaos/ImplicitObject.h"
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
#include "PhysicsEngine/BodyInstance.h"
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

void DebugDrawTraceResults(const Chaos::FImplicitObject* Shape, const FTransform3d& ShapeTransform, const FVector4d& TraceVector, const TArrayView<FHitResult>& Hits)
{
#if CHAOS_DEBUG_DRAW
	if (!bPhysicsSceneDebugDrawTraces)
	{
		return;
	}

	DebugDrawLineTraceResults(ShapeTransform.GetTranslation(), TraceVector, Hits, FColor::Green);

	if (Shape != nullptr)
	{
		for (const FHitResult& Hit : Hits)
		{
			Chaos::DebugDraw::DrawShape(Chaos::FRigidTransform3(Hit.Location, ShapeTransform.GetRotation()), Shape, nullptr, FColor::Red, 0.0f);
		}
	}
#endif
}

void DebugDrawOverlapResults(const Chaos::FImplicitObject* Shape, const FTransform3d& ShapeTransform, const TArrayView<FOverlapResult>& Hits)
{
#if CHAOS_DEBUG_DRAW
	if (!bPhysicsSceneDebugDrawOverlaps)
	{
		return;
	}

	FColor QueryShapeColor = (Hits.IsEmpty()) ? FColor::Black : FColor::Cyan;
	FColor HitShapeColor = FColor::Red;

	if (Shape != nullptr)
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

namespace
{
	// Replaces each component of Scale that is nearly zero with a small number. This uses the same test and value as
	// GetValidRigidBodyTransform in VerseRigidBody.cpp and ComputeScalingVectors in BodyInstance.cpp, so that the query
	// scale is the same as the scale of the physics body.
	FVector GetValidQueryScale(const FVector& Scale)
	{
		return FVector(
			FMath::IsNearlyZero(Scale.X) ? UE_KINDA_SMALL_NUMBER : Scale.X,
			FMath::IsNearlyZero(Scale.Y) ? UE_KINDA_SMALL_NUMBER : Scale.Y,
			FMath::IsNearlyZero(Scale.Z) ? UE_KINDA_SMALL_NUMBER : Scale.Z);
	}

	// Returns the scale of InOwnerQueryTransform divided by the scale of InOwnerCurrentTransform, for each component
	FVector GetRelativeQueryScale(const FTransform& InOwnerQueryTransform, const FTransform& InOwnerCurrentTransform)
	{
		return GetValidQueryScale(InOwnerQueryTransform.GetScale3D()) /
			GetValidQueryScale(InOwnerCurrentTransform.GetScale3D());
	}

	// Creates the geometry of each shape in Shapes at Scale, in the same way as FBodyInstance::UpdateBodyScale. Shapes
	// must be all the shapes of the physics body of BodyInstance. OutGeometry receives one entry for each shape. An
	// entry is null if FBodyInstance::UpdateBodyScale cannot scale the type of its shape.
	void CreateShapeGeometryAtScale(
		const FBodyInstance& BodyInstance, const TArray<Chaos::FShapeInstanceProxy*>& Shapes, const FVector& Scale,
		TArray<Chaos::FImplicitObjectPtr>& OutGeometry)
	{
		TArray<FPhysicsShapeHandle> ShapeHandles;
		ShapeHandles.Reserve(Shapes.Num());
		for (Chaos::FShapeInstanceProxy* Shape : Shapes)
		{
			ShapeHandles.Emplace(Shape, BodyInstance.GetPhysicsActor());
		}
		BodyInstance.CreateScaledShapeGeometry_AssumesLocked(ShapeHandles, Scale, OutGeometry);
		check(OutGeometry.Num() == Shapes.Num());
	}

	// Returns Shape with Scale applied in the local space of the shape, in the same way as the shapes of a physics
	// body are scaled. Negative components of Scale are treated as positive.
	// - A sphere scales its radius by the smallest component of Scale.
	// - A capsule (along Z) scales its radius by the larger of the X and Y components, and its half height by the Z
	//   component. The half height includes the radius. The radius is limited to the half height.
	FCollisionShape GetScaledCollisionShape(const FCollisionShape& Shape, const FVector& Scale)
	{
		const FVector AbsScale = Scale.GetAbs();
		switch (Shape.ShapeType)
		{
		case ECollisionShape::Box:
			return FCollisionShape::MakeBox(Shape.GetBox() * AbsScale);
		case ECollisionShape::Sphere:
			return FCollisionShape::MakeSphere(static_cast<float>(Shape.GetSphereRadius() * AbsScale.GetMin()));
		case ECollisionShape::Capsule:
		{
			const float HalfHeight = static_cast<float>(Shape.GetCapsuleHalfHeight() * AbsScale.Z);
			const float Radius = FMath::Min(
				static_cast<float>(Shape.GetCapsuleRadius() * FMath::Max(AbsScale.X, AbsScale.Y)), HalfHeight);
			return FCollisionShape::MakeCapsule(Radius, HalfHeight);
		}
		default:
			return Shape;
		}
	}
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

		for (const FVerseRigidBodySharedPtr& RigidBody : RigidBodies)
		{
			if (!RigidBody)
			{
				continue;
			}
			RigidBody->AddReferencedObjects(InOwner, Collector);
		}
	}

	FVersePhysicsScene::FVersePhysicsScene(UWorld* InWorld, collision_volume_internal* InDummyVolume, mesh_part_cache* InMeshPartCache)
		: World(InWorld)
		, QueryConvertor(nullptr)
		, DummyVolume(InDummyVolume)
		, MeshPartCache(InMeshPartCache)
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

		UnregisterFromPhysicsScene();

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
		ClearBodyTracking();
	}

	void FVersePhysicsScene::ReleaseOnOwnerDestroy()
	{
		// Runs from BeginDestroy. A purge calls BeginDestroy on every unreachable object before it frees any of them, so
		// the body owners are still allocated and the bodies can be terminated as a scene-removal notification would.
		if (GetFPhysSceneForTeardown() != nullptr)
		{
			OnRemovingFromScene();
			return;
		}

		// The FPhysScene went with the world and took the solver and the post-tick delegate. A body whose own notification
		// was skipped still holds its proxy, whose solver pointer now dangles: TermBody would read the dead solver and so
		// would the proxy destructor. Drop the handle instead; the proxy stays leaked, as the solver already left it.
		for (FVerseRigidBodySharedPtr& RigidBody : RigidBodies)
		{
			if (RigidBody)
			{
				RigidBody->GetBodyInstance().SetPhysicsActor(nullptr);
				RigidBody->PhysicsScene = nullptr;
			}
		}
		ClearBodyTracking();

		UnregisterFromPhysicsScene();
	}

	void FVersePhysicsScene::ClearBodyTracking()
	{
		RigidBodies.Reset();
		DynamicRigidBodies.Reset();
		ValidProxies.Reset();
		BodiesWithPriorContacts.Reset();
		ProxyToBody.Reset();
		LastProcessedCollisionTime = -1.0;
	}

	void FVersePhysicsScene::UnregisterFromPhysicsScene()
	{
		if (FPhysScene* PhysicsScene = GetFPhysSceneForTeardown())
		{
			// Stop listening to collision events
			Chaos::FEventManager* EventManager = PhysicsScene->GetSolver()->GetEventManager();
			EventManager->UnregisterHandler(Chaos::EEventType::Collision, this);

			if (PostPhysicsTickHandle.IsValid())
			{
				PhysicsScene->OnPhysScenePostTick.Remove(PostPhysicsTickHandle);
			}
		}

		// The post-tick delegate dies with the FPhysScene, so the handle is stale once the world is gone
		PostPhysicsTickHandle.Reset();
	}

	FPhysScene* FVersePhysicsScene::GetFPhysScene()
	{
		if (UWorld* ResolvedWorld = World.Get())
		{
			return ResolvedWorld->GetPhysicsScene();
		}
		return nullptr;
	}

	FPhysScene* FVersePhysicsScene::GetFPhysSceneForTeardown() const
	{
		// Only reached from scene removal or BeginDestroy, never after the purge has freed anything
		if (UWorld* ResolvedWorld = World.GetEvenIfUnreachable())
		{
			return ResolvedWorld->GetPhysicsScene();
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

	FHitPlaceholders FVersePhysicsScene::GetHitPlaceholders() const
	{
		return FHitPlaceholders{ DummyVolume, MeshPartCache };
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
		FVerseRigidBody* InRigidBody, const FTransform3d& InOwnerQueryTransform,
		const FTransform3d& InOwnerCurrentTransform,
		const TFunctionRef<void(const FOverlapResult& Hit, int32 SourceShapeIndex)>& InResultVisitor) const
	{
		using namespace Chaos;
		// TODO: Use ImplicitObject and go straight to Chaos query API

		UWorld* ResolvedWorld = World.Get();
		if ((ResolvedWorld == nullptr) || (InRigidBody == nullptr) || (InRigidBody->GetOwner() == nullptr))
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
		UWorldExecutionSubsystem::FlushPhysicsTransforms(ResolvedWorld);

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

		// The transforms of the physics objects have no scale, because the current scale of the owner is in their
		// geometry. So the scale of the owner is removed from CurrentWorldToOwner, and QueryOwnerToWorld has only the
		// scale relative to the current scale. This scales the offset of each physics object from the owner.
		FTransform QueryOwnerToWorld = InOwnerQueryTransform;
		QueryOwnerToWorld.SetScale3D(GetRelativeQueryScale(InOwnerQueryTransform, InOwnerCurrentTransform));
		FTransform CurrentWorldToOwner = InOwnerCurrentTransform;
		CurrentWorldToOwner.SetScale3D(FVector::One());
		CurrentWorldToOwner = CurrentWorldToOwner.Inverse();

		int SourceDummyShapeIndex = -1;
		TArray<FOverlapResult> Hits;

		// The query scale is usually the same as the current scale. Then the current geometry of each shape already
		// has the query scale. If the scales are different, each shape is rebuilt at the query scale.
		const FVector QueryScale = InOwnerQueryTransform.GetScale3D();
		const bool bRebuildShapes = !QueryScale.Equals(InOwnerCurrentTransform.GetScale3D(), UE_KINDA_SMALL_NUMBER);
		TArray<Chaos::FImplicitObjectPtr> RebuiltGeometry;
		for (Chaos::FPhysicsObjectHandle PhysicsObject : PhysicsObjects)
		{
			TArray<Chaos::FShapeInstanceProxy*> Shapes = Interface->GetAllThreadShapes({ &PhysicsObject, 1 });

			const FTransform CurrentObjectToWorld = Interface->GetTransform(PhysicsObject);
			const FTransform ObjectToOwner = CurrentObjectToWorld * CurrentWorldToOwner;
			const FTransform QueryObjectToWorld = ObjectToOwner * QueryOwnerToWorld;

			if (bRebuildShapes)
			{
				CreateShapeGeometryAtScale(InRigidBody->GetBodyInstance(), Shapes, QueryScale, RebuiltGeometry);
			}

			for (int32 ShapeIndex = 0; ShapeIndex < Shapes.Num(); ++ShapeIndex)
			{
				Chaos::FShapeInstanceProxy* Shape = Shapes[ShapeIndex];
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

				// A rebuilt shape is null if FBodyInstance::UpdateBodyScale cannot scale its type. Then the query uses
				// the current geometry.
				const Chaos::FImplicitObject* RebuiltShapeGeometry =
					bRebuildShapes ? RebuiltGeometry[ShapeIndex].GetReference() : nullptr;

				Hits.Reset();
				if (RebuiltShapeGeometry)
				{
					FPhysicsInterface::GeomOverlapMulti(
						ResolvedWorld, *RebuiltShapeGeometry,
						QueryObjectToWorld.GetLocation(), QueryObjectToWorld.GetRotation(),
						Hits, TraceChannel, QueryParams, ResponseParams, ObjectParams);
				}
				else
				{
					FPhysicsInterface::GeomOverlapMulti(
						ResolvedWorld, GeomCollection, QueryObjectToWorld.GetLocation(), QueryObjectToWorld.GetRotation(),
						Hits, TraceChannel, QueryParams, ResponseParams, ObjectParams);
				}

				// The geometry of the shape is at the query scale, so the draw transform has no scale
				const Chaos::FImplicitObject* DrawGeometry =
					RebuiltShapeGeometry ? RebuiltShapeGeometry : Shape->GetGeometry();
				const FTransform DrawTransform(QueryObjectToWorld.GetRotation(), QueryObjectToWorld.GetLocation());
				DebugDrawOverlapResults(DrawGeometry, DrawTransform, Hits);

				for (const FOverlapResult& Hit : Hits)
				{
					InResultVisitor(Hit, SourceDummyShapeIndex);
				}
			}
		}

	}

	void FVersePhysicsScene::OverlapRigidBody(
		FVerseRigidBody* InRigidBody, const FTransform3d& InOwnerQueryTransform,
		const FTransform3d& InOwnerCurrentTransform,
		const FOverlapHitFunctorRef& InOutHitCollector) const
	{
		OverlapRigidBodyInternal(InRigidBody, InOwnerQueryTransform, InOwnerCurrentTransform,
			[this, InRigidBody, &InOwnerQueryTransform, &InOutHitCollector](const FOverlapResult& Hit, int32 /*SourceShapeIndex*/)
			{
				// TODO: This should be the child entity that owns the Shape.
				// Currently we do not support welding so it will always be the rigid body entity.
				// Null source mesh_part: the query geometry is a whole mesh_component. The owner is
				// not cast to mesh_component, since a body may be owned by a non-mesh component.
				for (overlap_hit& OverlapHit : FromFOverlapResult(Hit, InRigidBody->GetOwner(), nullptr, InOwnerQueryTransform, QueryConvertor, GetHitPlaceholders()))
				{
					if (OverlapHit.TargetComponent.IsInitialized())
					{
						InOutHitCollector(OverlapHit);
					}
				}
			});
	}

	void FVersePhysicsScene::EntityOverlapRigidBody(
		FVerseRigidBody* InRigidBody, const FTransform3d& InOwnerQueryTransform,
		const FTransform3d& InOwnerCurrentTransform,
		const FEntityHitFunctorRef& InOutEntityCollector)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FVersePhysicsScene::EntityOverlapRigidBody);

		OverlapRigidBodyInternal(InRigidBody, InOwnerQueryTransform, InOwnerCurrentTransform,
			[this, &InOutEntityCollector](const FOverlapResult& Hit, int32 /*SourceShapeIndex*/)
			{
				// No hit is built here, so no placeholders are needed.
				if (entity* TargetEntity = ResolveOverlapTargetEntity(Hit, QueryConvertor))
				{
					InOutEntityCollector(TargetEntity);
				}
			});
	}

	void FVersePhysicsScene::TraceRigidBody(
		FVerseRigidBody* InRigidBody, const FTransform3d& InOwnerQueryTransform, const FVector3d& InTraceDelta,
		const FTransform3d& InOwnerCurrentTransform,
		const FSweepHitFunctorRef& InOutHitCollector) const
	{
		UWorld* ResolvedWorld = World.Get();
		if ((ResolvedWorld == nullptr) || (InRigidBody == nullptr) || (InRigidBody->GetOwner() == nullptr))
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
		UWorldExecutionSubsystem::FlushPhysicsTransforms(ResolvedWorld);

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

		// The transforms of the physics objects have no scale, because the current scale of the owner is in their
		// geometry. So the scale of the owner is removed from CurrentWorldToOwner, and QueryOwnerToWorld has only the
		// scale relative to the current scale. This scales the offset of each physics object from the owner.
		FTransform QueryOwnerToWorld = InOwnerQueryTransform;
		QueryOwnerToWorld.SetScale3D(GetRelativeQueryScale(InOwnerQueryTransform, InOwnerCurrentTransform));
		FTransform CurrentWorldToOwner = InOwnerCurrentTransform;
		CurrentWorldToOwner.SetScale3D(FVector::One());
		CurrentWorldToOwner = CurrentWorldToOwner.Inverse();

		TArray<FHitResult> AllHits;
		TArray<FHitResult> Hits;

		// The query scale is usually the same as the current scale. Then the current geometry of each shape already
		// has the query scale. If the scales are different, each shape is rebuilt at the query scale.
		const FVector QueryScale = InOwnerQueryTransform.GetScale3D();
		const bool bRebuildShapes = !QueryScale.Equals(InOwnerCurrentTransform.GetScale3D(), UE_KINDA_SMALL_NUMBER);
		TArray<Chaos::FImplicitObjectPtr> RebuiltGeometry;
		for (Chaos::FPhysicsObjectHandle PhysicsObject : PhysicsObjects)
		{
			TArray<Chaos::FShapeInstanceProxy*> Shapes = Interface->GetAllThreadShapes({ &PhysicsObject, 1 });

			const FTransform CurrentObjectToWorld = Interface->GetTransform(PhysicsObject);
			const FTransform ObjectToOwner = CurrentObjectToWorld * CurrentWorldToOwner;
			const FTransform QueryObjectToWorld = ObjectToOwner * QueryOwnerToWorld;

			if (bRebuildShapes)
			{
				CreateShapeGeometryAtScale(InRigidBody->GetBodyInstance(), Shapes, QueryScale, RebuiltGeometry);
			}

			for (int32 ShapeIndex = 0; ShapeIndex < Shapes.Num(); ++ShapeIndex)
			{
				Chaos::FShapeInstanceProxy* Shape = Shapes[ShapeIndex];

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

				// A rebuilt shape is null if FBodyInstance::UpdateBodyScale cannot scale its type. Then the sweep uses
				// the current geometry.
				const Chaos::FImplicitObject* RebuiltShapeGeometry =
					bRebuildShapes ? RebuiltGeometry[ShapeIndex].GetReference() : nullptr;

				const FVector SweepStart = QueryObjectToWorld.GetLocation();
				const FVector SweepEnd = SweepStart + InTraceDelta;
				if (RebuiltShapeGeometry)
				{
					FPhysicsInterface::GeomSweepMulti(
						ResolvedWorld, *RebuiltShapeGeometry, QueryObjectToWorld.GetRotation(), Hits, SweepStart, SweepEnd,
						TraceChannel, QueryParams, ResponseParams.CollisionResponse);
				}
				else
				{
					FPhysicsGeometryCollection GeomCollection = FPhysicsInterface::GetGeometryCollection(ShapeHandle);
					FPhysicsInterface::GeomSweepMulti(ResolvedWorld, GeomCollection, QueryObjectToWorld.GetRotation(), Hits,
						SweepStart, SweepEnd, TraceChannel, QueryParams, ResponseParams.CollisionResponse);
				}

				const Chaos::FImplicitObject* DrawGeometry =
					RebuiltShapeGeometry ? RebuiltShapeGeometry : Shape->GetGeometry();
				DebugDrawTraceResults(DrawGeometry, QueryObjectToWorld, InTraceDelta, Hits);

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
			for (sweep_hit& SweepHit : FromFHitResult(Hit, InRigidBody->GetOwner(), nullptr, InOwnerQueryTransform, QueryConvertor, GetHitPlaceholders()))
			{
				if (SweepHit.TargetComponent.IsInitialized())
				{
					InOutHitCollector(SweepHit);
				}
			}
		}
	}

	void FVersePhysicsScene::OverlapShape(
		const collision_volume* InShape, const FTransform3d& InShapeTransform,
		const FOverlapHitFunctorRef& InOutHitCollector) const
	{
		using namespace Chaos;

		// TODO: Use ImplicitObject and go straight to Chaos query API
		UWorld* ResolvedWorld = World.Get();
		if ((ResolvedWorld == nullptr) || (InShape == nullptr))
		{
			return;
		}

		// Flush pending scene-graph transform pushes so the query sees moves made earlier this frame
		UWorldExecutionSubsystem::FlushPhysicsTransforms(ResolvedWorld);

		ECollisionChannel QueryChannel = ECollisionChannel::ECC_Visibility;
		FCollisionQueryParams QueryParams = FCollisionQueryParams();
		FCollisionResponseParams QueryResponses = FCollisionResponseParams(ECR_Overlap);
		FTransform3d QueryShapeTransform = InShape->GetLocalFTransform() * InShapeTransform;
		// The scale of QueryShapeTransform includes the scale of InShapeTransform and the scale of the local transform
		// of InShape
		FCollisionShape QueryShape =
			GetScaledCollisionShape(InShape->GetFCollisionShape(), QueryShapeTransform.GetScale3D());

		TArray<FOverlapResult> Hits;

		ResolvedWorld->OverlapMultiByChannel(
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
			for (overlap_hit& OverlapHit : FromFOverlapResult(Hit, nullptr, nullptr, InShapeTransform, QueryConvertor, GetHitPlaceholders()))
			{
				if (OverlapHit.TargetComponent.IsInitialized())
				{
					InOutHitCollector(OverlapHit);
				}
			}
		}
	}

	void FVersePhysicsScene::TraceShape(
		const collision_volume* InShape, const FTransform3d& InShapeTransform, const FVector3d& InTraceDelta,
		const FSweepHitFunctorRef& InOutHitCollector) const
	{
		using namespace Chaos;

		// TODO: Use ImplicitObject and go straight to Chaos query API
		UWorld* ResolvedWorld = World.Get();
		if (ResolvedWorld == nullptr)
		{
			return;
		}

		// Flush pending scene-graph transform pushes so the query sees moves made earlier this frame
		UWorldExecutionSubsystem::FlushPhysicsTransforms(ResolvedWorld);

		ECollisionChannel QueryChannel = ECollisionChannel::ECC_Visibility;
		FCollisionQueryParams QueryParams = FCollisionQueryParams();
		FCollisionResponseParams QueryResponses = FCollisionResponseParams(ECR_Overlap);
		FTransform3d QueryShapeTransform = InShape->GetLocalFTransform() * InShapeTransform;
		// The scale of QueryShapeTransform includes the scale of InShapeTransform and the scale of the local transform
		// of InShape
		FCollisionShape QueryShape =
			GetScaledCollisionShape(InShape->GetFCollisionShape(), QueryShapeTransform.GetScale3D());

		TArray<FHitResult> Hits;

		ResolvedWorld->SweepMultiByChannel(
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
			for (sweep_hit& SweepHit : FromFHitResult(Hit, nullptr, nullptr, InShapeTransform, QueryConvertor, GetHitPlaceholders()))
			{
				if (SweepHit.TargetComponent.IsInitialized())
				{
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
		UWorld* ResolvedWorld = World.Get();
		if (ResolvedWorld == nullptr)
		{
			return;
		}

		// Flush pending scene-graph transform pushes so the query sees moves made earlier this frame
		UWorldExecutionSubsystem::FlushPhysicsTransforms(ResolvedWorld);

		ECollisionChannel QueryChannel = ECollisionChannel::ECC_Visibility;
		FCollisionQueryParams QueryParams = FCollisionQueryParams();
		FCollisionResponseParams QueryResponses = FCollisionResponseParams(ECR_Overlap);

		TArray<FHitResult> Hits;

		ResolvedWorld->LineTraceMultiByChannel(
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
			for (sweep_hit& SweepHit : FromFHitResult(Hit, nullptr, nullptr, FTransform(InTraceStart), QueryConvertor, GetHitPlaceholders()))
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
