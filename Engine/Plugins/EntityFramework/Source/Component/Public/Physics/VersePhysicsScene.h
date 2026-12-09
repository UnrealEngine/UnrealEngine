// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Chaos/Real.h"
#include "Engine/World.h"
#include "Collision/CollisionQuery.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Collision/CollisionVolume.h"
#include "RigidPhysicsCoreFwd.h"

#define UE_API COMPONENT_API

class FChaosScene;
class ICollisionQueryActorConvertor;
class UActorEntitySubsystem;
class UWorld;
class FReferenceCollector;

struct FCollisionQueryParams;
struct FHitResult;
struct FOverlapResult;

namespace Chaos
{
	struct FCollisionEventData;
}

namespace verse
{
	class component;

	// A wrapper around FPhysScene
	class FVersePhysicsScene : public TSharedFromThis<FVersePhysicsScene>
	{
		friend class FVerseRigidBody;

	public:
		UE_API void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

		UE_API FVersePhysicsScene(UWorld* InWorld, collision_volume_internal* InDummyVolume, mesh_part_cache* InMeshPartCache);
		UE_API ~FVersePhysicsScene();

		// The objects the hit converters in CollisionQuery.h need. Both are owned by physics_scene_component.
		UE_API FHitPlaceholders GetHitPlaceholders() const;

		// Called when the physics scene component wss added to the world simulation
		UE_API void OnAddedToScene();

		// Called when the physics scene component is about to be removed from the world simulation
		UE_API void OnRemovingFromScene();

		// Called when the owning component is destroyed without a scene-removal notification. The normal
		// teardown while the FPhysScene still exists; once the world is gone the bodies can only be detached.
		UE_API void ReleaseOnOwnerDestroy();

		// Finds the overlaps that InRigidBody would have if its owner were at InOwnerQueryTransform.
		// - InOwnerQueryTransform is the world transform at which the query places the owner.
		// - InOwnerCurrentTransform is the world transform of the owner now.
		// The query treats each physics body as if its transform relative to the owner during the query is the same as
		// now. The scale of InOwnerQueryTransform replaces the current scale of the owner. If the
		// scales are different, each shape is rebuilt at the query scale with FBodyInstance::UpdateBodyScale rules.
		// InOutHitCollector receives each overlap.
		UE_API void OverlapRigidBody(
			FVerseRigidBody* InRigidBody, const FTransform3d& InOwnerQueryTransform,
			const FTransform3d& InOwnerCurrentTransform, const FOverlapHitFunctorRef& InOutHitCollector) const;

		// Finds the entities that InRigidBody would overlap if its owner were at InOwnerQueryTransform.
		// - InOwnerQueryTransform is the world transform at which the query places the owner.
		// - InOwnerCurrentTransform is the world transform of the owner now.
		// The query treats each physics body as if its transform relative to the owner during the query is the same as
		// now. The scale of InOwnerQueryTransform replaces the current scale of the owner. If the
		// scales are different, each shape is rebuilt at the query scale with FBodyInstance::UpdateBodyScale rules.
		// This is the same as OverlapRigidBody, but InOutEntityCollector receives only the entity of each overlap. An
		// entity can be received more than once.
		UE_API void EntityOverlapRigidBody(
			FVerseRigidBody* InRigidBody, const FTransform3d& InOwnerQueryTransform,
			const FTransform3d& InOwnerCurrentTransform, const FEntityHitFunctorRef& InOutEntityCollector);

		// Sweeps InRigidBody along InTraceDelta, starting as if its owner were at InOwnerQueryTransform.
		// - InOwnerQueryTransform is the world transform at which the sweep starts the owner.
		// - InTraceDelta is the displacement of the sweep, in world space.
		// - InOwnerCurrentTransform is the world transform of the owner now.
		// The sweep treats each physics body as if its transform relative to the owner during the sweep is the same as
		// now. The scale of InOwnerQueryTransform replaces the current scale of the owner. If the
		// scales are different, each shape is rebuilt at the query scale with FBodyInstance::UpdateBodyScale rules.
		// InOutHitCollector receives the hits in order of distance.
		UE_API void TraceRigidBody(
			FVerseRigidBody* InRigidBody, const FTransform3d& InOwnerQueryTransform,
			const FVector3d& InTraceDelta, const FTransform3d& InOwnerCurrentTransform,
			const FSweepHitFunctorRef& InOutHitCollector) const;

		// Finds the overlaps of InShape if it were at InShapeTransform.
		// - InShapeTransform is the world transform of the shape. The local transform of InShape is applied first.
		// The scale of InShapeTransform, and of the local transform of InShape, scales the shape. A sphere scales its
		// radius by the smallest component of the scale. A capsule scales its radius by the larger of the X and Y
		// components, and its half height (which includes the radius) by the Z component. The query uses the
		// ECC_Visibility channel, with an overlap response to all channels.
		// InOutHitCollector receives each overlap.
		UE_API void OverlapShape(
			const collision_volume* InShape, const FTransform3d& InShapeTransform,
			const FOverlapHitFunctorRef& InOutHitCollector) const;

		// Sweeps InShape along InTraceDelta, starting as if it were at InShapeTransform.
		// - InShapeTransform is the world transform of the shape. The local transform of InShape is applied first.
		// - InTraceDelta is the displacement of the sweep, in world space.
		// The scale of InShapeTransform, and of the local transform of InShape, scales the shape. A sphere scales its
		// radius by the smallest component of the scale. A capsule scales its radius by the larger of the X and Y
		// components, and its half height (which includes the radius) by the Z component. The sweep uses the
		// ECC_Visibility channel, with an overlap response to all channels, so it does not stop at the first hit.
		// InOutHitCollector receives the hits in order of distance.
		UE_API void TraceShape(
			const collision_volume* InShape, const FTransform3d& InShapeTransform, const FVector3d& InTraceDelta,
			const FSweepHitFunctorRef& InOutHitCollector) const;


		UE_API void AddRigidBody(const FVerseRigidBodySharedPtr& InRigidBody, const FTransform& InTransform);
		UE_API void RemoveRigidBody(const FVerseRigidBodySharedPtr& InRigidBody);

		/**
		 * This method requires the specified rigid body to be set up as dynamic and
		 * to be previously added to the scene by AddRigidBody.
		 * Any failed requirement will trigger a check.
		 */
		UE_API void AddDynamicRigidBody(const FVerseRigidBodySharedPtr& InRigidBody);

		/**
		 * This method requires the specified rigid body to not be set up as dynamic and
		 * to be previously added to the scene by AddRigidBody and to the list of dynamic
		 * rigid bodies by AddDynamicRigidBody.
 		 * Any failed requirement will trigger a check.
		 */
		UE_API void RemoveDynamicRigidBody(const FVerseRigidBodySharedPtr& InRigidBody);

		UE_API FPhysScene* GetFPhysScene();
		UWorld* GetWorld() const { return World.Get(); }

		UE_API void SetQueryConvertor(ICollisionQueryActorConvertor* InQueryConvertor);
		ICollisionQueryActorConvertor* GetQueryConvertor() const { return QueryConvertor; }

		UE_API void OnTearDownForReInstantiation();

		// Manage a set of proxies that have not been released so that we can validate proxy pointer passed
		// back from the physics thread to game thread (e.g., Collision Events).
		// InOwningBody, when non-null, is recorded in ProxyToBody so OnCollision can derive the set of
		// involved verse bodies cheaply from Chaos's PhysicsProxyToCollisionIndices map. Pass nullptr
		// (the default) for proxies not backed by an FVerseRigidBody — they still get tracked in
		// ValidProxies but won't receive verse collision callbacks.
		UE_API bool IsValidProxy(const IPhysicsProxyBase* InProxy) const;
		UE_API void RegisterProxy(const IPhysicsProxyBase* InProxy, FVerseRigidBody* InOwningBody = nullptr);
		UE_API void UnregisterProxy(const IPhysicsProxyBase* InProxy);

		// Called by FVerseRigidBody handlers that ended their dispatch with non-empty
		// prior-contact state, to ensure they get re-dispatched next frame so they can
		// emit exit events even if they aren't in next frame's collision data.
		UE_API void NotifyBodyHadContactThisFrame(FVerseRigidBody* InBody);

	private:
		UE_API void OnPostPhysicsTick(FChaosScene* PhysicsScene);

		// Finds the overlaps for OverlapRigidBody and EntityOverlapRigidBody, which have the same parameters.
		// InResultVisitor receives each overlap, with the index of the query shape. The index counts the shapes of all
		// the physics objects of InRigidBody.
		UE_API void OverlapRigidBodyInternal(
			FVerseRigidBody* InRigidBody, const FTransform3d& InOwnerQueryTransform,
			const FTransform3d& InOwnerCurrentTransform,
			const TFunctionRef<void(const FOverlapResult& Hit, int32 SourceShapeIndex)>& InResultVisitor) const;

		// Traces a line from InTraceStart along InTraceDelta, in world space. The trace uses the ECC_Visibility
		// channel, with an overlap response to all channels, so it does not stop at the first hit.
		// InOutHitCollector receives the hits in order of distance.
		UE_API void TraceLine(
			const FVector3d InTraceStart, const FVector3d& InTraceDelta,
			const FSweepHitFunctorRef& InOutHitCollector);

		void OnCollision(const Chaos::FCollisionEventData& CollisionEventData);

		// The FPhysScene for teardown. Unlike GetFPhysScene this still answers inside a purge, where the world can be
		// unreachable yet allocated, and keeps its FPhysScene until its FinishDestroy.
		FPhysScene* GetFPhysSceneForTeardown() const;

		// Unregisters from the FPhysScene if it still exists and clears the tick handle either way
		void UnregisterFromPhysicsScene();

		void ClearBodyTracking();

		// Weak: a component destroyed by GC can outlive its world
		TWeakObjectPtr<UWorld> World;
		TSet<FVerseRigidBodySharedPtr> RigidBodies;
		TSet<FVerseRigidBodySharedPtr> DynamicRigidBodies;
		FDelegateHandle PostPhysicsTickHandle;

		ICollisionQueryActorConvertor* QueryConvertor;
		collision_volume_internal* DummyVolume;
		mesh_part_cache* MeshPartCache;

		// Used by line traces as the source shape
		TObjectPtr<collision_point> TraceLinePoint;

		// Used to determine if a proxy is still valid when used on game thread (e.g., from Collision Events)
		TSet<const IPhysicsProxyBase*> ValidProxies;

		// Reverse lookup from physics proxy to its owning verse body, used by OnCollision
		// to derive the set of bodies involved in this frame's collisions cheaply.
		TMap<const IPhysicsProxyBase*, FVerseRigidBody*> ProxyToBody;

		// Bodies whose handlers ended last frame's dispatch with non-empty contact-tracking
		// state. They must be re-dispatched even if absent from this frame's collision data
		// so they can emit exit events. Populated via NotifyBodyHadContactThisFrame.
		TSet<FVerseRigidBody*> BodiesWithPriorContacts;

		// CollisionData.TimeCreated of the last collision-event buffer OnCollision processed
		// Used to skip GT ticks where PT didn't advance
		Chaos::FReal LastProcessedCollisionTime = -1.0;
	};

	UE_API void AddIgnoreActorsToQueryParamsFromShapes(const TArrayView<Chaos::FShapeInstanceProxy*>& Shapes, FCollisionQueryParams& InOutParams);
}

#undef UE_API