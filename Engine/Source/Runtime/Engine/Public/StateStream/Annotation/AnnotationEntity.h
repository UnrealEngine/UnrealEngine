// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "EntityStateStream.h"

class UWorld;

namespace UE::StateStream::Annotation
{
	/**
	 * Something drawn about the scene rather than as part of it: an icon, a wire shape, a debug line.
	 * Kinds are optional components (AnnotationComponents.h), so one entity can carry an icon, a shape list or both.
	 * Entity data is immutable after creation, so everything that can change lives in a component.
	 */
	struct FAnnotationEntity
	{
		DECLARE_ENTITY_REGISTERED_NAME(Annotation)

		/** Entity storage keeps a uint32 free-list link in freed slots, so an entity must be at least that large. */
		uint32 Padding = 0;
	};

	using FAnnotationHandle = TStateStreamHandle<FAnnotationEntity>;

	/**
	 * True when producers should create annotation entities instead of their legacy scene proxies. Producers read it
	 * only when creating render state; changing r.SceneAnnotations recreates all render state. Off while the state
	 * stream is disabled.
	 */
	ENGINE_API bool IsEnabled();

	/**
	 * Creates an annotation entity in World's game producer lane, unless OutHandle already holds one. Leaves OutHandle
	 * invalid when annotations are disabled or nothing in World consumes them, so the caller falls back to its legacy
	 * proxy. Game thread, or parallel work the game thread tagged as its own; the caller then writes the components.
	 */
	ENGINE_API void CreateEntity(FAnnotationHandle& OutHandle, UWorld* World);
}
