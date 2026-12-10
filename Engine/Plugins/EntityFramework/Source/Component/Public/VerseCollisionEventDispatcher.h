// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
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
	//
	// Not an FGCObject: the owning component must call AddReferencedObjects from its own AddReferencedObjects,
	// or the objects named by the tracked collisions are not kept alive. Registering one FGCObject per
	// component made every component destruction pay a linear search in UGCObjectReferencer::RemoveObject.
	class FVerseCollisionEventDispatcher
	{
	public:
		// Reports the objects named by the tracked collisions. ReferencingObject is the owning component.
		COMPONENT_API void AddReferencedObjects(FReferenceCollector& Collector, const UObject* ReferencingObject);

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
		// Collisions from the previous frame, keyed per far object and (entity, mesh_component, mesh_part)
		// so enters and exits are symmetric: a contact resolving to several parts reports a hit for each,
		// so each must report its own exit, and two actors with no entity report identical handles.
		//
		// The proxies are retained because an entry absent this frame may have a sleeping body rather than
		// no contact. Proxy is OUR proxy - identical for every entry - checked with IsValidProxy. The
		// target's proxy is checked against the recorded identity, so a target that is no longer the body
		// that entered exits at once while a sleeping one is kept. Neither proxy is dereferenced without
		// a registry confirming it.
		struct FTrackedCollision
		{
			const IPhysicsProxyBase* Proxy = nullptr;
			const IPhysicsProxyBase* TargetProxy = nullptr;

			// Strong references to the key's objects, so a Verse component removed from a live entity stays
			// alive until its exit is built. Reported by reference, so GC nulls them once marked garbage.
			TObjectPtr<UObject> TargetObject;
			TObjectPtr<UObject> BodyOwner;
		};
		using FTrackedCollisionMap = TMap<FCollisionTargetKey, FTrackedCollision>;
		FTrackedCollisionMap PreviousCollisions;
	};

} // verse
