// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ObjectTrackingTrace.h"

#include "ObjectTrackingTraceSubsystem.h"

#if UE_TRACE_OBJECT_TRACKING_ENABLED

#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "ObjectTrace.h"
#include "ObjectTrackingChannel.h"
#include "Trace/Trace.inl"

DEFINE_LOG_CATEGORY(LogObjectTracking);

#endif // UE_TRACE_OBJECT_TRACKING_ENABLED

////////////////////////////////////////////////////////////////////////////////////////////////////
// FObjectTrackingTrace interface
////////////////////////////////////////////////////////////////////////////////////////////////////

#if UE_TRACE_OBJECT_TRACKING_ENABLED
static UObjectTrackingTraceSubsystem* GetObjectTrackingSubsystem(const UObject* WorldContextObject)
{
	if (!WorldContextObject)
	{
		return nullptr;
	}
	const UWorld* World = WorldContextObject->GetWorld();
	return World ? World->GetSubsystem<UObjectTrackingTraceSubsystem>() : nullptr;
}
#endif // UE_TRACE_OBJECT_TRACKING_ENABLED

bool FObjectTrackingTrace::IsTracing()
{
#if UE_TRACE_OBJECT_TRACKING_ENABLED
	return UE_TRACE_CHANNELEXPR_IS_ENABLED(ObjectTrackingChannel);
#else
	return false;
#endif
}

void FObjectTrackingTrace::RegisterObject(const UObject* WorldContextObject, uint64 InObjectId, FStringView InName, FStringView InCategory)
{
#if UE_TRACE_OBJECT_TRACKING_ENABLED
	if (UObjectTrackingTraceSubsystem* Subsystem = GetObjectTrackingSubsystem(WorldContextObject))
	{
		Subsystem->RegisterObject(InObjectId, InName, InCategory);
	}
#endif
}

void FObjectTrackingTrace::UpdateObjectLocation(const UObject* WorldContextObject, uint64 InObjectId, const FVector& InLocation)
{
#if UE_TRACE_OBJECT_TRACKING_ENABLED
	if (UObjectTrackingTraceSubsystem* Subsystem = GetObjectTrackingSubsystem(WorldContextObject))
	{
		Subsystem->UpdateObjectLocation(InObjectId, InLocation);
	}
#endif
}

void FObjectTrackingTrace::UnregisterObject(const UObject* WorldContextObject, uint64 InObjectId)
{
#if UE_TRACE_OBJECT_TRACKING_ENABLED
	if (UObjectTrackingTraceSubsystem* Subsystem = GetObjectTrackingSubsystem(WorldContextObject))
	{
		Subsystem->UnregisterObject(InObjectId);
	}
#endif
}

void FObjectTrackingTrace::RecordObjectEvent(const UObject* WorldContextObject, uint64 InObjectId, FStringView InEventName, const FVector& InLocation)
{
#if UE_TRACE_OBJECT_TRACKING_ENABLED
	if (UObjectTrackingTraceSubsystem* Subsystem = GetObjectTrackingSubsystem(WorldContextObject))
	{
		Subsystem->RecordObjectEvent(InObjectId, InEventName, InLocation);
	}
#endif
}

void FObjectTrackingTrace::RecordActorEvent(AActor* InActor, FStringView InEventName, const TOptional<FVector> InLocation)
{
#if UE_TRACE_OBJECT_TRACKING_ENABLED
	if (UObjectTrackingTraceSubsystem* Subsystem = GetObjectTrackingSubsystem(InActor))
	{
		Subsystem->RecordActorEvent(InActor, InEventName, InLocation);
	}
#endif
}

void FObjectTrackingTrace::SetObjectProperty(const UObject* WorldContextObject, uint64 InObjectId, FStringView InKey, FStringView InValue)
{
#if UE_TRACE_OBJECT_TRACKING_ENABLED
	// Properties are not recorded while the channel is off.
	if (!IsTracing())
	{
		return;
	}
	if (UObjectTrackingTraceSubsystem* Subsystem = GetObjectTrackingSubsystem(WorldContextObject))
	{
		Subsystem->SetObjectProperty(InObjectId, InKey, InValue);
	}
#endif
}

void FObjectTrackingTrace::SetActorProperty(AActor* InActor, FStringView InKey, FStringView InValue)
{
#if UE_TRACE_OBJECT_TRACKING_ENABLED
	// Properties are not recorded while the channel is off.
	if (!IsTracing())
	{
		return;
	}
	if (UObjectTrackingTraceSubsystem* Subsystem = GetObjectTrackingSubsystem(InActor))
	{
		Subsystem->SetObjectProperty(FObjectTrace::GetObjectId(InActor), InKey, InValue);
	}
#endif
}
