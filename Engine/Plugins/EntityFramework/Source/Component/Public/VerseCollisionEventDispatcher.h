// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Component.h"
#include "Engine/EngineTypes.h"
#include "Collision/CollisionQuery.h"
#include "RigidPhysicsCoreFwd.h"
#include "Physics/EntityComponentChaosData.h"

namespace Chaos
{
	struct FCollisionEventData;
}

namespace verse
{
	class FVerseRigidBody;
	class subscribable_event_intrnl;
}

namespace verse
{

	// Utility for collecting collisions for a component (based on the rigid bodies it owns) and forwarding 
	// them to the component's collision subscribables. Intended to be held by value in the class
	// of collidable components.
	// TODO: Should be in RigidPhysicsCore, but see FVerseCollisionEventDispatcher::DispatchCollisions and
	// ComponentHasSleepingRigidBody which currently require knowledge of component types.
	class FVerseCollisionEventDispatcher : public FGCObject
	{
	public:
		// FGCObject interface
		COMPONENT_API virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
		virtual FString GetReferencerName() const override
		{
			return TEXT("FVerseCollisionEventDispatcher");
		}
		// End of FGCObject interface

		COMPONENT_API FVerseCollisionEventDispatcher();

		COMPONENT_API void Reset();

		// Returns true if the dispatcher ended this frame with non-empty PreviousCollisions state.
		// The caller should use that signal to ask the scene to re-dispatch the body next
		// frame (via FVerseRigidBody::NotifyHadContactThisFrame) so exit events still fire even
		// when the body has no current-frame collisions.
		COMPONENT_API bool DispatchCollisions(
			const FVersePhysicsScene* PhysicsScene,
			const TObjectPtr<component>& Component,
			TArrayView<const IPhysicsProxyBase*> Proxies,
			subscribable_event_intrnl* CollisionEnterEvent,
			subscribable_event_intrnl* CollisionEvent,
			subscribable_event_intrnl* CollisionExitEvent,
			const Chaos::FCollisionEventData& CollisionEventData
		);

		SIZE_T GetAllocatedSize() const
		{
			return PreviousCollisions.GetAllocatedSize();
		}

	private:
		TObjectPtr<collision_volume_internal> GetDummyCollisionVolume();

		// Collisions from the previous frame, keyed per (entity, mesh_component, mesh_part) rather than
		// per component so enters and exits are symmetric: a contact resolving to several parts reports
		// a hit for each, so each must report its own exit. Keying on the component alone gave one exit
		// for several enters, and no enter at all for a second part of an already-touching component.
		//
		// The proxy is retained because an entry absent this frame may have a sleeping body rather than
		// no contact. Note it is OUR proxy, not the target's - identical for every entry - so
		// IsValidProxy checks our own body, not the target's. A target released while ours sleeps is
		// carried forward with no exit; pre-existing, and why the exit builder validates the target too.
		//
		// The target component is retained for the exit hit's deprecated CollisionVolumes, which the key
		// cannot supply for a non-mesh target.
		struct FTrackedCollision
		{
			const IPhysicsProxyBase* Proxy = nullptr;
			TObjectPtr<verse::component> TargetComponent;
		};
		using FTrackedCollisionMap = TMap<mesh_hit_data, FTrackedCollision, FDefaultSetAllocator, TMeshHitDataIdentityKeyFuncs<FTrackedCollision>>;
		FTrackedCollisionMap PreviousCollisions;
		TObjectPtr<collision_volume_internal> DummyCollisionVolume;
	};

} // verse
