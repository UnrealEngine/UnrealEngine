// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Math/Vector.h"
#include "SceneGraph.scene_event.gen.h"
#include "UObject/Object.h"
#include "UObject/WeakObjectPtr.h"

#include "SceneGraph.transform_offset_event.gen.h"

class AActor;

namespace verse
{
	class entity;

	/**
	 * Sent to the entity owning a transform_component that is mirrored to an actor, giving that
	 * entity's components a chance to offset the entity transform from the actor transform.
	 * Receivers add to Offset and return false so every component gets a chance to contribute.
	 */
	class transform_offset_event : public UObject
	{
		TRANSFORM_OFFSET_EVENT_BODY()

	public:
		/** The entity the event was sent to. Receivers should ignore events raised for another entity. */
		TWeakObjectPtr<entity> Entity;

		/** The actor whose transform is mirrored to and from the entity's transform_component. */
		TWeakObjectPtr<AActor> Actor;

		/** World space translation added to the actor transform to produce the entity transform. */
		FVector Offset = FVector::ZeroVector;
	};
}
