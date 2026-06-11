// Copyright Epic Games, Inc. All Rights Reserved.
#include "VerseCollisionEventDispatcher.h"
#include "Entity.h"
#include "EventsData.h"
#include "ExecutionManager.h"
#include "MeshEntityComponent.h"
#include "PBDRigidsSolver.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "RigidBodyComponent.h"
#include "RigidPhysicsCore/Collision/CollisionQuery.h"
#include "RigidPhysicsCore/RigidBody/VerseRigidBody.h"
#include "RigidPhysicsCore/Scene/VersePhysicsScene.h"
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
		TArray<TObjectPtr<verse::component>> ComponentsArray;
		PreviousCollidingComponents.GenerateKeyArray(ComponentsArray);
		Collector.AddReferencedObjects(ComponentsArray);
		Collector.AddReferencedObject(DummyCollisionVolume);
	}

	FVerseCollisionEventDispatcher::FVerseCollisionEventDispatcher()
	{
	}

	void FVerseCollisionEventDispatcher::Reset()
	{
		PreviousCollidingComponents.Reset();
	}

	TObjectPtr<collision_volume_internal> FVerseCollisionEventDispatcher::GetDummyCollisionVolume()
	{
		if (!IsValid(DummyCollisionVolume))
		{
			DummyCollisionVolume = NewObject<collision_volume_internal>();
		}
		return DummyCollisionVolume;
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
			PreviousCollidingComponents.Reset();
			return false;
		}

		// TODO: CollisionEvents dispatches a generator so we should be creating collision_hit objects
		// on demand as the user iterates the generator, but for now we have to pass all events

		// TODO: The CollisionEnter/Exit below are based on new component interactions but should
		// probably be based on new shape interactions? However shapes are exposed to verse yet.

		// Get the set of new collisions
		TMap<TObjectPtr<component>, const IPhysicsProxyBase*> CurrentCollidingComponents;
		TArray<Chaos::FCollidingDataIndex> CollisionEnterEventIndices;
		for (Chaos::FCollisionEventDataIterator It(MakeArrayView(Proxies), CollisionEventData); It; ++It)
		{
			const Chaos::FCollidingDataIndex CollidingDataIndex = It.GetCurrentCollidingDataIndex();
			if (CollidingDataIndex.IsValid())
			{
				const Chaos::FCollidingData& Hit = CollisionEventData.CollisionData.AllCollisionsArray[CollidingDataIndex.GetIndex()];

				if (PhysicsScene->IsValidProxy(Hit.Proxy1) && PhysicsScene->IsValidProxy(Hit.Proxy2) && 
					CollisionEventData.PhysicsProxyToCollisionIndices.PhysicsProxyToIndicesMap.Find(Hit.Proxy1) &&
					CollisionEventData.PhysicsProxyToCollisionIndices.PhysicsProxyToIndicesMap.Find(Hit.Proxy2))
				{
					const IPhysicsProxyBase* CurrentProxy = (CollidingDataIndex.GetProxyIndex() == 0) ? Hit.Proxy1 : Hit.Proxy2;
					const IPhysicsProxyBase* OtherProxy = (CollidingDataIndex.GetProxyIndex() == 0) ? Hit.Proxy2 : Hit.Proxy1;
					component* OtherComponent = FEntityComponentChaosData::GetComponentFromPhysicsProxy(OtherProxy);

					if (OtherComponent != nullptr)
					{
						CurrentCollidingComponents.Add(OtherComponent, CurrentProxy);

						if (!PreviousCollidingComponents.Contains(OtherComponent))
						{
							CollisionEnterEventIndices.Add(It.GetCurrentCollidingDataIndex());
						}
					}
				}
			}
		}

		// Not strictly necessary, but we can skip everything below if we know there's nothing to do
		if (CurrentCollidingComponents.IsEmpty() && PreviousCollidingComponents.IsEmpty())
		{
			return false;
		}

		// Get the set of expired collisions
		// NOTE: Sleeping bodies will still be colliding, but won't be included in CollisionEventData
		// so we need to pretend that any previously colliding components with sleeping bodies are
		// still in the CurrentCollidingComponents list.
		// 
		// TODO: Ideally we would be tracking PreviouslyCollisionProxies, but there's no way to
		// know when a proxy is destroyed, so if a proxy is missing from the collision list
		// this frame it might be sleeping or destroyed - and we can't ask it which it is.
		// Perhaps the Enter/Stay/Exist info should come from the physics event system
		// since it had all that information available at some point.
		TSet<TObjectPtr<component>> CollisionExitComponents;
		for (TPair<TObjectPtr<verse::component>, const IPhysicsProxyBase*>& PreviousComponent : PreviousCollidingComponents)
		{
			if (!CurrentCollidingComponents.Contains(PreviousComponent.Key))
			{
				if (PhysicsScene->IsValidProxy(PreviousComponent.Value) && (ComponentHasSleepingRigidBody(Component) || ComponentHasSleepingRigidBody(PreviousComponent.Key)))
				{
					CurrentCollidingComponents.Add(PreviousComponent);
				}
				else
				{
					// Here this component might be invalid
					CollisionExitComponents.Add(PreviousComponent.Key);
				}
			}
		}

		// Remember the previously colliding components (include sleeping ones that aren't in the collision list)
		PreviousCollidingComponents = MoveTemp(CurrentCollidingComponents);

		// TEMP: Utility to convert FCollidingData to collision_hit and fill in dummy shapes until we add verse shape support
		const auto& CreateCollisionHit = [this](const Chaos::FCollisionEventData& CollisionEventData, Chaos::FCollidingDataIndex CollidingDataIndex) -> collision_hit
			{
				const Chaos::FCollidingData& Hit = CollisionEventData.CollisionData.AllCollisionsArray[CollidingDataIndex.GetIndex()];
				bool bSwapOrder = (CollidingDataIndex.GetProxyIndex() != 0);

				collision_hit CollisionHit = FromFCollidingData(Hit, bSwapOrder);

				// TEMP: report a dummy collision volume until we are creating verse collision volumes for mesh_components
				CollisionHit.CollisionVolumes.SourceVolume = GetDummyCollisionVolume();
				CollisionHit.CollisionVolumes.TargetVolume = GetDummyCollisionVolume();

				return CollisionHit;
			};

		// Dispatch new hits
		// TODO: when we have full generator support we should build and dispatch on demand
		// but for now we have to pre-build the whole array of hits
		TArray<collision_hit> CollisionEnterHits;
		for (Chaos::FCollidingDataIndex CollidingDataIndex : CollisionEnterEventIndices)
		{
			collision_hit CollisionHit = CreateCollisionHit(CollisionEventData, CollidingDataIndex);

			// Only collect hits against scenegraph objects
			if (CollisionHit.CollisionVolumes.SourceComponent.IsInitialized() && CollisionHit.CollisionVolumes.TargetComponent.IsInitialized())
			{
				CollisionEnterHits.Add(CollisionHit);
			}
		}
		if (!CollisionEnterHits.IsEmpty() && (CollisionEnterEvent != nullptr))
		{
			CollisionEnterEvent->Signal(FVerseValue(CollisionEnterHits));
		}

		// Dispatch continued hits
		// TODO: when we have full generator support we should build and dispatch on demand
		// but for now we have to pre-build the whole array of hits
		TArray<collision_hit> CollisionHits;
		for (Chaos::FCollisionEventDataIterator It(Proxies, CollisionEventData); It; ++It)
		{
			Chaos::FCollidingDataIndex CollidingDataIndex = It.GetCurrentCollidingDataIndex();
			const Chaos::FCollidingData& Hit = CollisionEventData.CollisionData.AllCollisionsArray[CollidingDataIndex.GetIndex()];

			if (CollidingDataIndex.IsValid() && PhysicsScene->IsValidProxy(Hit.Proxy1) && PhysicsScene->IsValidProxy(Hit.Proxy2) &&
				CollisionEventData.PhysicsProxyToCollisionIndices.PhysicsProxyToIndicesMap.Find(Hit.Proxy1) &&
				CollisionEventData.PhysicsProxyToCollisionIndices.PhysicsProxyToIndicesMap.Find(Hit.Proxy2))
			{
				collision_hit CollisionHit = CreateCollisionHit(CollisionEventData, CollidingDataIndex);

				// Only collect hits against scenegraph objects
				if (CollisionHit.CollisionVolumes.SourceComponent.IsInitialized() && CollisionHit.CollisionVolumes.TargetComponent.IsInitialized())
				{
					CollisionHits.Add(CollisionHit);
				}
			}
		}
		if (!CollisionHits.IsEmpty() && (CollisionEvent != nullptr))
		{
			CollisionEvent->Signal(FVerseValue(CollisionHits));
		}

		// Dispatch expired hits
		// TODO: when we have full generator support we should build and dispatch on demand
		// but for now we have to pre-build the whole array of hits
		TArray<collision_volume_pair> CollisionVolumePairs;
		for (const TObjectPtr<component>& CollisionExitComponent : CollisionExitComponents)
		{
			collision_volume_pair CollisionVolumePair;
			CollisionVolumePair.SourceComponent = Component;
			CollisionVolumePair.TargetComponent = CollisionExitComponent;

			CollisionVolumePair.SourceVolume = GetDummyCollisionVolume();
			CollisionVolumePair.TargetVolume = GetDummyCollisionVolume();

			CollisionVolumePairs.Add(CollisionVolumePair);
		}
		if (!CollisionVolumePairs.IsEmpty() && (CollisionExitEvent != nullptr))
		{
			CollisionExitEvent->Signal(FVerseValue(CollisionVolumePairs));
		}

		// True if we still have something to track next frame (sleeping bodies, or
		// components we're currently in contact with that may need exit events later).
		return !PreviousCollidingComponents.IsEmpty();
	}

} // verse