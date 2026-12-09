// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Common/PagedArray.h"
#include "TraceServices/Model/AnalysisSession.h"
#include "Templates/UniquePtr.h"
#include "IObjectTrackingProvider.h"

class FObjectTrackingProvider : public IObjectTrackingProvider
{
public:
	FObjectTrackingProvider(TraceServices::IAnalysisSession& InSession);

	void AppendWorldStart(uint64 InWorldId, const TCHAR* InMapName, EObjectTrackingNetMode InNetMode, double InTimestamp);
	void AppendWorldEnd(uint64 InWorldId, double InTimestamp);
	void AppendObjectDescription(uint64 InWorldId, uint64 InObjectId, const TCHAR* InName, const TCHAR* InCategory);
	void AppendObjectUpdate(uint64 InWorldId, double InTimestamp, uint64 InObjectId, FVector InLocation);
	void AppendObjectEvent(uint64 InWorldId, double InTimestamp, uint64 InObjectId, const TCHAR* InEventName, FVector InLocation);
	void AppendObjectDeactivation(uint64 InWorldId, double InTimestamp, uint64 InObjectId);
	void AppendObjectProperty(uint64 InWorldId, double InTimestamp, uint64 InObjectId, const TCHAR* InKey, const TCHAR* InValue);

	//~ Begin IObjectTrackingProvider Interface
	virtual uint32 GetChangeSerial() const override;
	virtual uint32 GetFilterSetSerial() const override;

	virtual uint32 GetWorldCount() const override;
	virtual void EnumerateWorlds(TFunctionRef<void(const FObjectTrackingWorldInfo&)> InCallback) const override;
	virtual void EnumerateWorldsAtTime(double InTime, TFunctionRef<void(const FObjectTrackingWorldInfo&)> InCallback) const override;
	virtual bool ReadWorld(uint64 InWorldId, TFunctionRef<void(const FObjectTrackingWorldInfo&)> InCallback) const override;

	virtual void EnumerateObjects(uint64 InWorldId, TFunctionRef<void(const FTrackedObjectInfo&)> InCallback) const override;
	virtual void EnumerateObjectsAtTime(uint64 InWorldId, double InTime, TFunctionRef<void(const FTrackedObjectInfo&)> InCallback) const override;
	virtual bool ReadObjectAtTime(uint64 InWorldId, uint64 InObjectId, double InTime, TFunctionRef<void(const FTrackedObjectInfo&)> InCallback) const override;

	virtual void EnumerateObjectUpdates(uint64 InWorldId, uint64 InObjectId, double InStartTime, double InEndTime, TFunctionRef<void(const FTrackedObjectUpdate&)> InCallback) const override;
	virtual TOptional<FVector> GetObjectLocationAtTime(uint64 InWorldId, uint64 InObjectId, double InTime) const override;

	virtual void EnumerateCategories(TFunctionRef<void(const TCHAR*)> InCallback) const override;
	virtual void EnumerateEventTypes(TFunctionRef<void(const TCHAR*)> InCallback) const override;
	virtual void EnumerateEventsInRange(uint64 InWorldId, double InStartTime, double InEndTime, TFunctionRef<void(const FTrackedObjectEvent&)> InCallback) const override;

	virtual void EnumerateObjectPropertiesAtTime(uint64 InWorldId, uint64 InObjectId, double InTime,
		TFunctionRef<void(const FTrackedObjectProperty&)> InCallback) const override;
	virtual void EnumeratePropertyKeys(TFunctionRef<void(const TCHAR*, TConstArrayView<const TCHAR*>, bool)> InCallback) const override;
	//~ End IObjectTrackingProvider Interface

private:
	struct FActiveSpan
	{
		double Start = 0.0;
		double End = TNumericLimits<double>::Max();
	};

	struct FObjectRecord
	{
		FTrackedObjectInfo Info;

		// Activation intervals in chronological order. A span opens on the object's first ObjectUpdate, closes
		// on ObjectDeactivation / WorldEnd, and a later ObjectUpdate opens a fresh one. Multiple spans therefore
		// arise from a deactivate-then-reactivate sequence, so a reactivated object keeps its earlier intervals
		// and "present at time T" stays consistent with the retained position history.
		TArray<FActiveSpan> Spans;
	};

	struct FWorldRecord
	{
		FObjectTrackingWorldInfo Info;

		// Spans open on WorldStart and close on WorldEnd.
		// WorldEnd is emitted when a world is unloaded, or when the channel turns off.
		TArray<FActiveSpan> Spans;
	};

	// Lazily create the per-world paged arrays (TPagedArray needs the session allocator at construction).
	TraceServices::TPagedArray<FTrackedObjectUpdate>& GetOrCreateUpdates(uint64 InWorldId);
	TraceServices::TPagedArray<FTrackedObjectEvent>& GetOrCreateEvents(uint64 InWorldId);

	TraceServices::IAnalysisSession& Session;

	uint32 ChangeSerial = 0;

	// Bumped when a new distinct category / event-type name is first seen (see AddDistinctString). Lets the
	// filter UI rebuild its checkbox list on set changes without reacting to the high-frequency position updates
	// that move ChangeSerial.
	uint32 FilterSetSerial = 0;

	TMap<uint64, FWorldRecord> Worlds;

	// Per world -> per object -> record (identity + active time spans).
	TMap<uint64, TMap<uint64, FObjectRecord> > ObjectsPerWorld;

	// Per world -> flat paged array of position updates, appended in analysis order. Session-allocated paged
	// storage avoids the multi-million-element realloc-copy a plain TArray would incur as the capture grows.
	// Entries stay non-decreasing in Timestamp because TraceServices delivers events chronologically from the
	// single game-thread logger.
	// Held via TUniquePtr because TPagedArray requires the session allocator at construction (created lazily).
	TMap<uint64, TUniquePtr<TraceServices::TPagedArray<FTrackedObjectUpdate>>> ObjectUpdatesPerWorld;

	// Per world -> per object -> indices into ObjectUpdatesPerWorld[World].
	// Each object maintains an ordered array of the updates for that object.
	// Using TArray and not TPagedArray here since the payload is smaller (uint64) and each
	// individual object contains fewer updates than ObjectUpdatesPerWorld.
	// Objects that only push 1 location would waste a whole page in TPagedArray.
	TMap<uint64, TMap<uint64, TArray<uint64> > > ObjectToUpdatesPerWorld;

	// Per world -> flat paged array of object events, appended in analysis (chronological) order; see note above.
	TMap<uint64, TUniquePtr<TraceServices::TPagedArray<FTrackedObjectEvent>>> ObjectEventsPerWorld;

	// Distinct category / event-type strings (interned session strings), for the filter UI.
	TArray<const TCHAR*> Categories;
	TArray<const TCHAR*> EventTypes;

	struct FPropertyChange
	{
		double Timestamp = 0.0;
		// nullptr when the property was cleared.
		const TCHAR* Value = nullptr;
	};

	// Chronological changes of one property of one object. Properties change rarely, so these stay small.
	struct FPropertyTimeline
	{
		const TCHAR* Key = nullptr;
		TArray<FPropertyChange> Changes;
	};

	// Per world -> per object -> one timeline per key. Separate from ObjectsPerWorld because properties can arrive
	// before the object's description, and an object without a description must not be enumerated.
	TMap<uint64, TMap<uint64, TArray<FPropertyTimeline>>> ObjectPropertiesPerWorld;

	struct FPropertyKeyValues
	{
		const TCHAR* Key = nullptr;
		// Distinct values in first-seen order. Emptied once the key has too many values to be filterable.
		TArray<const TCHAR*> Values;
		bool bTooManyValues = false;
	};

	// Distinct non-empty values seen per property key, for the filter UI.
	TArray<FPropertyKeyValues> PropertyKeyValues;

	// Appends a cleared change to every property of this world that is set, at InTimestamp.
	void ClearAllObjectProperties(uint64 InWorldId, double InTimestamp);

	// Same for the properties of one object, e.g. on its deactivation.
	void ClearObjectProperties(uint64 InWorldId, double InTimestamp, uint64 InObjectId);

	static void ClearPropertyTimelines(TArray<FPropertyTimeline>& InOutTimelines, double InTimestamp);
};
