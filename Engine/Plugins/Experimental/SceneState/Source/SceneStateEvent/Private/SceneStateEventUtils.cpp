// Copyright Epic Games, Inc. All Rights Reserved.

#include "SceneStateEventUtils.h"
#include "SceneStateEventSchema.h"
#include "SceneStateEventSchemaHandle.h"
#include "SceneStateEventStream.h"
#include "SceneStateEventSubsystem.h"
#include "SceneStateEventTemplate.h"
#include "StructUtils/InstancedStruct.h"

namespace UE::SceneState
{

bool PushEvent(USceneStateEventStream* InEventStream, const FSceneStateEventSchemaHandle& InEventSchemaHandle, FInstancedStruct&& InEventData)
{
	if (!InEventStream)
	{
		return false;
	}

	const USceneStateEventSchemaObject* EventSchema = InEventSchemaHandle.GetEventSchema();
	if (!EventSchema)
	{
		return false;
	}

	InEventStream->PushEvent(EventSchema->CreateEvent(MoveTemp(InEventData)));
	return true;
}

bool PushEvent(USceneStateEventStream* InEventStream, const FSceneStateEventTemplate& InEventTemplate)
{
	return PushEvent(InEventStream, InEventTemplate.GetEventSchemaHandle(), FInstancedStruct(InEventTemplate.GetEventData()));
}

bool BroadcastEvent(const FSceneStateEventSchemaHandle& InEventSchemaHandle, FInstancedStruct&& InEventData)
{
	USceneStateEventSubsystem* const EventSubsystem = USceneStateEventSubsystem::Get();
	if (!EventSubsystem)
	{
		return false;
	}

	const USceneStateEventSchemaObject* EventSchema = InEventSchemaHandle.GetEventSchema();
	if (!EventSchema)
	{
		return false;
	}

	const FSharedStruct Event = EventSchema->CreateEvent(MoveTemp(InEventData));

	EventSubsystem->ForEachEventStream(
		[&Event](USceneStateEventStream& InEventStream)
		{
			InEventStream.PushEvent(Event);
		});

	return true;
}

bool BroadcastEvent(const FSceneStateEventTemplate& InEventTemplate)
{
	return BroadcastEvent(InEventTemplate.GetEventSchemaHandle(), FInstancedStruct(InEventTemplate.GetEventData()));
}

} // UE::SceneState
