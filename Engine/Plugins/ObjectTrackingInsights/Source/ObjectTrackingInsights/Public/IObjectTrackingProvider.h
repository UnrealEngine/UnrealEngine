// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Misc/Optional.h"
#include "TraceServices/Model/AnalysisSession.h"

#define UE_API OBJECTTRACKINGINSIGHTS_API

// This API mirrors the experimental ObjectTracking trace event format

// mirror ENetMode
enum class EObjectTrackingNetMode : uint8
{
	Standalone,
	DedicatedServer,
	ListenServer,
	Client
};

struct FObjectTrackingWorldInfo
{
	uint64 WorldId = 0;
	const TCHAR* MapName = nullptr;
	EObjectTrackingNetMode NetMode = EObjectTrackingNetMode::Standalone;
};

/** An object's description. */
struct FTrackedObjectInfo
{
	/** Caller-chosen id, unique within a world. */
	uint64 Id = 0;
	/** Display name to show in Insights. */
	const TCHAR* Name = nullptr;
	/** Free-form category string chosen at registration (e.g. "Player", "Door"). */
	const TCHAR* Category = nullptr;
};

/** Location snapshot for this object. */
struct FTrackedObjectUpdate
{
	double Timestamp = 0.0;
	uint64 ObjectId = 0;
	FVector Location = FVector::ZeroVector;
};

/** Named event associated with an object and a location. */
struct FTrackedObjectEvent
{
	double Timestamp = 0.0;
	uint64 ObjectId = 0;
	/** Description of this event. */
	const TCHAR* Name = nullptr;
	/** Location where the event happened. It can be different from the object's location. */
	FVector Location = FVector::ZeroVector;
};

/** Value of an object's property at a given time. */
struct FTrackedObjectProperty
{
	/** Name of the property. */
	const TCHAR* Key = nullptr;
	/** Value of the property. Never empty: cleared properties are not reported. */
	const TCHAR* Value = nullptr;
};

/**
 * Interface for tracked-object data recovered from an ObjectTracking trace.
 * All the public methods of this class require the caller to hold a TraceServices::FAnalysisSessionReadScope on the owning analysis session
 */
class IObjectTrackingProvider : public TraceServices::IProvider
{
public:

	// Gets a serial number that increments when the object tracking data changes.
	virtual uint32 GetChangeSerial() const = 0;

	// Gets a serial number that increments when the distinct set of categories / event-type names changes
	virtual uint32 GetFilterSetSerial() const = 0;

	virtual uint32 GetWorldCount() const = 0;
	virtual void EnumerateWorlds(TFunctionRef<void(const FObjectTrackingWorldInfo&)> InCallback) const = 0;
	virtual void EnumerateWorldsAtTime(double InTime, TFunctionRef<void(const FObjectTrackingWorldInfo&)> InCallback) const = 0;
	virtual bool ReadWorld(uint64 InWorldId, TFunctionRef<void(const FObjectTrackingWorldInfo&)> InCallback) const = 0;

	virtual void EnumerateObjects(uint64 InWorldId, TFunctionRef<void(const FTrackedObjectInfo&)> InCallback) const = 0;
	virtual void EnumerateObjectsAtTime(uint64 InWorldId, double InTime, TFunctionRef<void(const FTrackedObjectInfo&)> InCallback) const = 0;
	virtual bool ReadObjectAtTime(uint64 InWorldId, uint64 InObjectId, double InTime, TFunctionRef<void(const FTrackedObjectInfo&)> InCallback) const = 0;

	virtual void EnumerateObjectUpdates(uint64 InWorldId, uint64 InObjectId, double InStartTime, double InEndTime, TFunctionRef<void(const FTrackedObjectUpdate&)> InCallback) const = 0;

	/**
	 * Last known location at or before InTime, or an unset optional when there is no data (unknown world/object,
	 * or no update at/before InTime).
	 */
	virtual TOptional<FVector> GetObjectLocationAtTime(uint64 InWorldId, uint64 InObjectId, double InTime) const = 0;

	/** Distinct category strings seen across all objects. (non null) */
	virtual void EnumerateCategories(TFunctionRef<void(const TCHAR*)> InCallback) const = 0;
	/** Distinct event-type names seen across all events. (non-null) */
	virtual void EnumerateEventTypes(TFunctionRef<void(const TCHAR*)> InCallback) const = 0;
	/** Events (across all objects of this world) whose timestamp falls in [InStartTime, InEndTime]. */
	virtual void EnumerateEventsInRange(uint64 InWorldId, double InStartTime, double InEndTime, TFunctionRef<void(const FTrackedObjectEvent&)> InCallback) const = 0;

	/** Maximum number of distinct values a property key can have and still be listed by EnumeratePropertyKeys. */
	static constexpr int32 MaxFilterableValuesPerKey = 256;

	/**
	 * Properties of this object that are set at InTime, in the order their keys were first seen for this object.
	 * Keys and values are session strings: equal strings share the same pointer, and compare case-sensitively.
	 */
	virtual void EnumerateObjectPropertiesAtTime(uint64 InWorldId, uint64 InObjectId, double InTime,
		TFunctionRef<void(const FTrackedObjectProperty&)> InCallback) const = 0;
	/**
	 * Distinct property keys and the distinct values seen for each (for filtering). Keys with more than
	 * MaxFilterableValuesPerKey values (e.g. per-object names) report no values and bTooManyValues.
	 */
	virtual void EnumeratePropertyKeys(
		TFunctionRef<void(const TCHAR* /*Key*/, TConstArrayView<const TCHAR*> /*Values*/, bool /*bTooManyValues*/)> InCallback) const = 0;
};

UE_API FName GetObjectTrackingProviderName();
UE_API const IObjectTrackingProvider* ReadObjectTrackingProvider(const TraceServices::IAnalysisSession& InSession);

#undef UE_API
