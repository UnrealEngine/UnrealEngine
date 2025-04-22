// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

class USceneStateEventStream;
struct FInstancedStruct;
struct FSceneStateEventSchemaHandle;
struct FSceneStateEventTemplate;

namespace UE::SceneState
{
	/**
	 * Pushes an event to the given event stream
	 * @param InEventStream the stream to push the event to
	 * @param InEventSchemaHandle handle to the event schema used to create the event
	 * @param InEventData the event payload. Must match the event schema struct
	 * @return true if the event was pushed successfully, false otherwise
	 */
	SCENESTATEEVENT_API bool PushEvent(USceneStateEventStream* InEventStream, const FSceneStateEventSchemaHandle& InEventSchemaHandle, FInstancedStruct&& InEventData);

	/**
	 * Pushes an event to the given event stream
	 * @param InEventStream the stream to push the event to
	 * @param InEventTemplate the template used to create the event
	 * @return true if the event was pushed successfully, false otherwise
	 */
	SCENESTATEEVENT_API bool PushEvent(USceneStateEventStream* InEventStream, const FSceneStateEventTemplate& InEventTemplate);

	/**
	 * Broadcasts an event to the every registered event stream
	 * @param InEventSchemaHandle handle to the event schema used to create the event
	 * @param InEventData the event payload. Must match the event schema struct
	 * @return true if the event was broadcasted successfully, false otherwise
	 */
	SCENESTATEEVENT_API bool BroadcastEvent(const FSceneStateEventSchemaHandle& InEventSchemaHandle, FInstancedStruct&& InEventData);

	/**
	 * Broadcasts an event to the every registered event stream
	 * @param InEventTemplate the template used to create the event
	 * @return true if the event was broadcasted successfully, false otherwise
	 */
	SCENESTATEEVENT_API bool BroadcastEvent(const FSceneStateEventTemplate& InEventTemplate);

} // UE::SceneState
