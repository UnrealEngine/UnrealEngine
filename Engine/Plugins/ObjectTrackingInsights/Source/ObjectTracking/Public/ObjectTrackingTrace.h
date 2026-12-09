// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Containers/StringView.h"
#include "Trace/Trace.h"

class AActor;

/**
 * This API is experimental and subject to change
 * 
 * ObjectTracking trace offers a channel that records object positions, named events and properties to Insights' Spatial tab.
 *
 * Enable with -trace=ObjectTracking.
 *
 * Use the UE_TRACE_OBJECT_* macros or the UGameFeatureAction_TrackObjects to record objects positions and events.
 *
 * Events are instantaneous. Properties are key/value states that hold until they change (e.g. "State" = "Idle"),
 * so Insights can show an object's state at any time. Only changes are traced. Properties cost nothing while the channel is
 * off: they are neither traced nor remembered, so a property set before the channel was enabled is unknown to the trace
 * until it changes again. Enable the channel from the start (-trace=ObjectTracking) to capture every state.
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

	// Sets a property of this object. Only traced when the value changes. An empty value clears the property.
	// Keys and values are case-sensitive. The arguments are only evaluated while the channel is on, so building the value
	// (e.g. formatting a string) costs nothing otherwise. Game thread only.
	#define UE_TRACE_OBJECT_PROPERTY(WorldContext, ObjectId, Key, Value) \
		do { if (FObjectTrackingTrace::IsTracing()) \
		{ FObjectTrackingTrace::SetObjectProperty((WorldContext), (ObjectId), (Key), (Value)); } } while (0)

	// Actor-centric property helper. Game thread only.
	#define UE_TRACE_OBJECT_ACTOR_PROPERTY(Actor, Key, Value) \
		do { if (FObjectTrackingTrace::IsTracing()) { FObjectTrackingTrace::SetActorProperty((Actor), (Key), (Value)); } } while (0)
#else
	#define UE_TRACE_OBJECT_REGISTER(...)
	#define UE_TRACE_OBJECT_LOCATION(...)
	#define UE_TRACE_OBJECT_UNREGISTER(...)
	#define UE_TRACE_OBJECT_EVENT(...)
	#define UE_TRACE_OBJECT_ACTOR_EVENT(...)
	#define UE_TRACE_OBJECT_ACTOR_EVENT_AT(...)
	#define UE_TRACE_OBJECT_PROPERTY(...)
	#define UE_TRACE_OBJECT_ACTOR_PROPERTY(...)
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

	/**
	 * Sets a property of the given object. In Insights, the value holds until it is set again or cleared, and is shown while the
	 * object is active. Setting the current value again traces nothing, so this can be called every time the state is evaluated.
	 * The object doesn't need to be registered yet, which avoids ordering constraints with automatic actor tracking.
	 * Unregistering the object clears its properties: if it is registered again, they are unknown until set again.
	 * Does nothing while the channel is off. Prefer the UE_TRACE_OBJECT_PROPERTY macros, which also skip evaluating their arguments.
	 * Only call from game thread
	 * @param WorldContextObject World associated with this object.
	 * @param InObjectId Unique identifier for this object
	 * @param InKey Name of the property (e.g. "State")
	 * @param InValue New value of the property. Empty clears the property.
	 */
	OBJECTTRACKING_API static void SetObjectProperty(const UObject* WorldContextObject, uint64 InObjectId, FStringView InKey, FStringView InValue);

	/**
	 * Helper for properties of an Actor. Does nothing while the channel is off.
	 * Only call from game thread
	 */
	OBJECTTRACKING_API static void SetActorProperty(AActor* InActor, FStringView InKey, FStringView InValue);
};

