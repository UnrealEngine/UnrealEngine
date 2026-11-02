// Copyright Epic Games, Inc. All Rights Reserved.
#include "VerseCollisionEventDispatcher.h"
#include "Entity.h"
#include "EventsData.h"
#include "ExecutionManager.h"
#include "MeshEntityComponent.h"
#include "MeshPart.h"
#include "PBDRigidsSolver.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "RigidBodyComponent.h"
#include "Collision/CollisionQuery.h"
#include "Physics/VerseRigidBody.h"
#include "Physics/VersePhysicsScene.h"
#include "TransformEntityComponent.h"
#include "VerseEvent.h"

namespace verse
{
	namespace
	{
		// This is used in FVerseCollisionEventDispatcher::DispatchCollisions to prevent us form removing sleeping
		// bodies from the active collisions list, so that we don't dispatch CollisionExit events for them.
		// NOTE: if the component's body was disabled or destroyed, we do not want that event, so this function
		// only returns true for components with active rigid bodies that are also asleep.
		bool IsSleepingRigidBody(FVerseRigidBody* Body)
		{
			return (Body != nullptr) && Body->IsInScene() && Body->IsSleeping();
		}

		bool ComponentHasSleepingRigidBody(component* Component)
		{
			if (mesh_component* MeshComponent = Cast<mesh_component>(Component))
			{
				return IsSleepingRigidBody(MeshComponent->GetVerseRigidBody());
			}
			else if (rigid_body_component* RigidBodyComponent = Cast<rigid_body_component>(Component))
			{
				return IsSleepingRigidBody(RigidBodyComponent->GetVerseRigidBody());
			}

			// TODO: If we have more component types owning bodies this will need to be handled. Might need an interface...
			return false;
		}
	}

	void FVerseCollisionEventDispatcher::AddReferencedObjects(FReferenceCollector& Collector)
	{
		// Keeps everything named by a tracked collision alive so that the exit hit built from it next
		// frame stays constructible. Copies are collected rather than the stored keys themselves, as the
		// previous per-component tracking also did: references are kept but not nulled in place, and it
		// is the IsValidProxy check in DispatchCollisions that retires stale entries.
		TArray<TObjectPtr<UObject>> ReferencedObjects;
		ReferencedObjects.Reserve(PreviousCollisions.Num() * 4);
		for (const TPair<mesh_part_handle_data, FTrackedCollision>& PreviousCollision : PreviousCollisions)
		{
			if (PreviousCollision.Value.TargetComponent != nullptr)
			{
				ReferencedObjects.Add(PreviousCollision.Value.TargetComponent);
			}

			const mesh_part_handle_data& TargetMeshPartHandleData = PreviousCollision.Key;
			if (TargetMeshPartHandleData.Entity.IsSet())
			{
				ReferencedObjects.Add(TargetMeshPartHandleData.Entity.GetValue().Get());
			}
			if (TargetMeshPartHandleData.MeshComponent.IsSet())
			{
				ReferencedObjects.Add(TargetMeshPartHandleData.MeshComponent.GetValue().Get());
			}
			if (TargetMeshPartHandleData.MeshPart.IsSet())
			{
				ReferencedObjects.Add(TargetMeshPartHandleData.MeshPart.GetValue().Get());
			}
		}
		Collector.AddReferencedObjects(ReferencedObjects);
	}

	FVerseCollisionEventDispatcher::FVerseCollisionEventDispatcher()
	{
	}

	void FVerseCollisionEventDispatcher::Reset()
	{
		PreviousCollisions.Reset();
	}

	bool FVerseCollisionEventDispatcher::DispatchCollisions(
		const FVersePhysicsScene* PhysicsScene,
		const TObjectPtr<component>& Component,
		TArrayView<const IPhysicsProxyBase*> Proxies,
		subscribable_event_intrnl* CollisionEnterEvent,
		subscribable_event_intrnl* CollisionEvent,
		subscribable_event_intrnl* CollisionExitEvent,
		const Chaos::FCollisionEventData& CollisionEventData)
	{
		// Skip the entire dispatch when no Verse code is subscribed. Drop prior state so a
		// future subscriber sees fresh "enter" events rather than stale "exit" events.
		const bool bAnyListeners =
			(CollisionEnterEvent != nullptr && CollisionEnterEvent->HasListeners())
			|| (CollisionEvent != nullptr && CollisionEvent->HasListeners())
			|| (CollisionExitEvent != nullptr && CollisionExitEvent->HasListeners());
		if (!bAnyListeners)
		{
			PreviousCollisions.Reset();
			return false;
		}

		// TODO: CollisionEvents dispatches a generator so we should be creating collision_hit objects
		// on demand as the user iterates the generator, but for now we have to pass all events

		// TODO: The CollisionEnter/Exit below are based on new (component, mesh_part) interactions but
		// should probably be based on new shape interactions. However shapes are not exposed to verse yet.

		// A single pass over this frame's contacts: builds each hit once and records which target it
		// was built for, so that enter and exit transitions are tracked per (entity, mesh_component,
		// mesh_part). A contact resolving to several target mesh_parts yields a hit per part, and each
		// part enters and exits on its own.
		const FHitPlaceholders HitPlaceholders = PhysicsScene->GetHitPlaceholders();
		FTrackedCollisionMap CurrentCollisions;
		TArray<collision_hit> CollisionEnterHits;
		TArray<collision_hit> CollisionHits;
		for (Chaos::FCollisionEventDataIterator It(Proxies, CollisionEventData); It; ++It)
		{
			const Chaos::FCollidingDataIndex CollidingDataIndex = It.GetCurrentCollidingDataIndex();
			if (!CollidingDataIndex.IsValid())
			{
				continue;
			}

			const Chaos::FCollidingData& Hit = CollisionEventData.CollisionData.AllCollisionsArray[CollidingDataIndex.GetIndex()];
			if (!PhysicsScene->IsValidProxy(Hit.Proxy1) || !PhysicsScene->IsValidProxy(Hit.Proxy2)
				|| !CollisionEventData.PhysicsProxyToCollisionIndices.PhysicsProxyToIndicesMap.Find(Hit.Proxy1)
				|| !CollisionEventData.PhysicsProxyToCollisionIndices.PhysicsProxyToIndicesMap.Find(Hit.Proxy2))
			{
				continue;
			}

			const bool bSwapOrder = (CollidingDataIndex.GetProxyIndex() != 0);
			const IPhysicsProxyBase* CurrentProxy = bSwapOrder ? Hit.Proxy2 : Hit.Proxy1;

			// Resolved the same way FromFCollidingData resolves its target, and retained per tracked
			// collision so an exit can be rebuilt for a target that is no longer reachable. The hit
			// itself no longer names either component.
			component* HitTargetComponent = FEntityComponentChaosData::GetComponentFromPhysicsProxy(bSwapOrder ? Hit.Proxy1 : Hit.Proxy2);

			// Source mesh_part is deliberately left unset: these are mesh_component-level collision
			// events, not mesh_part has_collision callbacks.
			TArray<mesh_part_handle_data, TInlineAllocator<2>> HitTargetMeshPartHandleData;
			TArray<collision_hit, TInlineAllocator<2>> ContactHits = FromFCollidingData(Hit, bSwapOrder, HitPlaceholders, nullptr, &HitTargetMeshPartHandleData);

			for (int32 HitIndex = 0; HitIndex < ContactHits.Num(); ++HitIndex)
			{
				collision_hit& CollisionHit = ContactHits[HitIndex];

				// FromFCollidingData already drops any contact whose source has no entity or whose
				// target resolves to no component, so only the parallel target data is checked here.
				if (!HitTargetMeshPartHandleData.IsValidIndex(HitIndex) || (HitTargetComponent == nullptr))
				{
					continue;
				}

				const mesh_part_handle_data& TargetMeshPartHandleData = HitTargetMeshPartHandleData[HitIndex];

				// Several contacts can land on the same target mesh_part in one frame; only the first
				// counts as entering it. Each still reports its own continued hit, since they describe
				// different contact points.
				const bool bEnteredEarlierThisFrame = CurrentCollisions.Contains(TargetMeshPartHandleData);
				CurrentCollisions.Add(TargetMeshPartHandleData, FTrackedCollision{ CurrentProxy, HitTargetComponent });

				if (!bEnteredEarlierThisFrame && !PreviousCollisions.Contains(TargetMeshPartHandleData))
				{
					CollisionEnterHits.Add(CollisionHit);
				}

				// The continued event reports every current contact, including those that just entered.
				CollisionHits.Add(CollisionHit);
			}
		}

		// Not strictly necessary, but we can skip everything below if we know there's nothing to do
		if (CurrentCollisions.IsEmpty() && PreviousCollisions.IsEmpty())
		{
			return false;
		}

		// Get the set of expired collisions
		// NOTE: Sleeping bodies will still be colliding, but won't be included in CollisionEventData
		// so we need to pretend that any previously colliding components with sleeping bodies are
		// still in the CurrentCollisions map.
		// 
		// TODO: Ideally we would be tracking PreviouslyCollisionProxies, but there's no way to
		// know when a proxy is destroyed, so if a proxy is missing from the collision list
		// this frame it might be sleeping or destroyed - and we can't ask it which it is.
		// Perhaps the Enter/Stay/Exist info should come from the physics event system
		// since it had all that information available at some point.
		TArray<TPair<mesh_part_handle_data, FTrackedCollision>> CollisionExitTargets;
		for (const TPair<mesh_part_handle_data, FTrackedCollision>& PreviousCollision : PreviousCollisions)
		{
			if (CurrentCollisions.Contains(PreviousCollision.Key))
			{
				continue;
			}

			component* PreviousComponent = PreviousCollision.Value.TargetComponent.Get();

			if (PhysicsScene->IsValidProxy(PreviousCollision.Value.Proxy) && IsValid(PreviousComponent) && (ComponentHasSleepingRigidBody(Component) || ComponentHasSleepingRigidBody(PreviousComponent)))
			{
				CurrentCollisions.Add(PreviousCollision);
			}
			else
			{
				// The target may be destroyed, so the exit is rebuilt from the recorded handle data.
				CollisionExitTargets.Add(PreviousCollision);
			}
		}

		// Remember the collisions we are tracking (include sleeping ones that aren't in the collision list)
		PreviousCollisions = MoveTemp(CurrentCollisions);

		// Dispatch new, continued and expired hits.
		// TODO: when we have full generator support we should build and dispatch on demand
		// but for now we have to pre-build the whole array of hits
		if (!CollisionEnterHits.IsEmpty() && (CollisionEnterEvent != nullptr))
		{
			CollisionEnterEvent->Signal(FVerseValue(CollisionEnterHits));
		}

		if (!CollisionHits.IsEmpty() && (CollisionEvent != nullptr))
		{
			CollisionEvent->Signal(FVerseValue(CollisionHits));
		}

		// Exits report a collision_hit with no contact points, matching the enter and continue events
		// and the mesh_part-level exit event on has_collision_impl. One is reported per target
		// mesh_part that stopped touching, pairing with the per-part enters above.
		TArray<collision_hit> CollisionExitHits;
		for (const TPair<mesh_part_handle_data, FTrackedCollision>& CollisionExitTarget : CollisionExitTargets)
		{
			TOptional<collision_hit> CollisionExitHit = MakeCollisionExitHit(Component.Get(), CollisionExitTarget.Value.TargetComponent.Get(), CollisionExitTarget.Key, HitPlaceholders);
			if (!CollisionExitHit.IsSet())
			{
				continue;
			}

			CollisionExitHits.Add(MoveTemp(*CollisionExitHit));
		}
		if (!CollisionExitHits.IsEmpty() && (CollisionExitEvent != nullptr))
		{
			CollisionExitEvent->Signal(FVerseValue(CollisionExitHits));
		}

		// True if we still have something to track next frame (sleeping bodies, or
		// meshes we're currently in contact with that may need exit events later).
		return !PreviousCollisions.IsEmpty();
	}

} // verse
