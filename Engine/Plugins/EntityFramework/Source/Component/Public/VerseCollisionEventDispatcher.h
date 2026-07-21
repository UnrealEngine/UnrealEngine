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

		// Returns true if the dispatcher ended this frame with non-empty PreviousCollidingComponents
		// state. The caller should use that signal to ask the scene to re-dispatch the body next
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
			return PreviousCollidingComponents.GetAllocatedSize();
		}

	private:
		TObjectPtr<collision_volume_internal> GetDummyCollisionVolume();

		TMap<TObjectPtr<verse::component>, const IPhysicsProxyBase*> PreviousCollidingComponents;
		TObjectPtr<collision_volume_internal> DummyCollisionVolume;
	};

} // verse
