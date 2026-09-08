// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/StringView.h"
#include "Trace/Trace.h"

class AActor;

/**
 * This API is experimental and subject to change
 * 
 * ObjectTracking trace offers a channel that records object positions and named events to Insights' Spatial tab.
 *
 * Enable with -trace=ObjectTracking.
 *
 * Use the UE_TRACE_OBJECT_* macros or the UGameFeatureAction_TrackObjects to record objects positions and events.
 */

#ifndef UE_TRACE_OBJECT_TRACKING_ENABLED
	#define UE_TRACE_OBJECT_TRACKING_ENABLED (UE_TRACE_ENABLED && !UE_BUILD_SHIPPING)
#endif // UE_TRACE_OBJECT_TRACKING_ENABLED

#if UE_TRACE_OBJECT_TRACKING_ENABLED
OBJECTTRACKING_API DECLARE_LOG_CATEGORY_EXTERN(LogObjectTracking, Log, All);
#endif // UE_TRACE_OBJECT_TRACKING_ENABLED

#if UE_TRACE_OBJECT_TRACKING_ENABLED
	// Registers or updates an object's name and category. Game thread only.
	#define UE_TRACE_OBJECT_REGISTER(WorldContext, ObjectId, Name, Category)	FObjectTrackingTrace::RegisterObject((WorldContext), (ObjectId), (Name), (Category))

	// Emits a location update for this object. Game thread only.
	#define UE_TRACE_OBJECT_LOCATION(WorldContext, ObjectId, Location)			FObjectTrackingTrace::UpdateObjectLocation((WorldContext), (ObjectId), (Location))

	// Signals the end of life for this object. Game thread only.
	#define UE_TRACE_OBJECT_UNREGISTER(WorldContext, ObjectId)					FObjectTrackingTrace::UnregisterObject((WorldContext), (ObjectId))

	// Emits a named event for this object. Game thread only.
	#define UE_TRACE_OBJECT_EVENT(WorldContext, ObjectId, EventName, Location)	FObjectTrackingTrace::RecordObjectEvent((WorldContext), (ObjectId), (EventName), (Location))

	// Actor-centric event helpers. Game thread only.
	#define UE_TRACE_OBJECT_ACTOR_EVENT(Actor, EventName)						FObjectTrackingTrace::RecordActorEvent((Actor), (EventName))
	#define UE_TRACE_OBJECT_ACTOR_EVENT_AT(Actor, EventName, Location)			FObjectTrackingTrace::RecordActorEvent((Actor), (EventName), (Location))
#else
	#define UE_TRACE_OBJECT_REGISTER(...)
	#define UE_TRACE_OBJECT_LOCATION(...)
	#define UE_TRACE_OBJECT_UNREGISTER(...)
	#define UE_TRACE_OBJECT_EVENT(...)
	#define UE_TRACE_OBJECT_ACTOR_EVENT(...)
	#define UE_TRACE_OBJECT_ACTOR_EVENT_AT(...)
#endif // UE_TRACE_OBJECT_TRACKING_ENABLED

/**
 * Static interface for recording tracked-object data
 */
class FObjectTrackingTrace
{
public:
	/** True while the ObjectTracking channel is active. */
	OBJECTTRACKING_API static bool IsTracing();

	/**
	 * Registers or updates an object for tracking
	 * Only call from game thread
	 * @param WorldContextObject World associated with this object.
	 * @param InObjectId Unique identifier for this object. Caller chosen, should be unique per world.
	 * @param InName Name of this object
	 * @param InCategory Category into which the object will be displayed in the trace.
	 */
	OBJECTTRACKING_API static void RegisterObject(const UObject* WorldContextObject, uint64 InObjectId, FStringView InName, FStringView InCategory);

	/**
	 * Updates the position of a registered object
	 * Only call from game thread
	 * @param WorldContextObject World associated with this object.
	 * @param InObjectId Unique identifier used to register this object
	 * @param InLocation Updated location
	 */
	OBJECTTRACKING_API static void UpdateObjectLocation(const UObject* WorldContextObject, uint64 InObjectId, const FVector& InLocation);

	/**
	 * Unregisters a previously registered object.
	 * Only call from game thread
	 * @param WorldContextObject World associated with this object.
	 * @param InObjectId Unique identifier used to register this object
	 */
	OBJECTTRACKING_API static void UnregisterObject(const UObject* WorldContextObject, uint64 InObjectId);

	/**
	 * Records an event associated with the given object.
	 * Only call from game thread
	 * @param WorldContextObject World associated with this object.
	 * @param InObjectId Unique identifier used to register this object
	 * @param InEventName Name of the event to record.
	 * @param InLocation The location at which the event happened.
	 */
	OBJECTTRACKING_API static void RecordObjectEvent(const UObject* WorldContextObject, uint64 InObjectId, FStringView InEventName, const FVector& InLocation);

	/**
	 * Helper for events associated with an Actor. InLocation can be set, or defaulted to the Actor's location
	 * Only call from game thread
	*/
	OBJECTTRACKING_API static void RecordActorEvent(AActor* InActor, FStringView InEventName, const TOptional<FVector> InLocation = TOptional<FVector>());
};

