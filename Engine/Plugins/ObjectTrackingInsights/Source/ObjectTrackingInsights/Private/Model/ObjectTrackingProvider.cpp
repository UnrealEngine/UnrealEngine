// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Model/ObjectTrackingProvider.h"

#include "Algo/BinarySearch.h"
#include "ObjectTrackingInsightsLog.h"

FName GetObjectTrackingProviderName()
{
	static const FName Name("ObjectTrackingProvider");
	return Name;
}

const IObjectTrackingProvider* ReadObjectTrackingProvider(const TraceServices::IAnalysisSession& InSession)
{
	return InSession.ReadProvider<IObjectTrackingProvider>(GetObjectTrackingProviderName());
}

// Appends InString if not already present. Returns true when it was newly added, false otherwise.
static bool AddDistinctString(TArray<const TCHAR*>& InOutArray, const TCHAR* InString)
{
	if (!InString)
	{
		return false;
	}
	for (const TCHAR* Existing : InOutArray)
	{
		// Might be worth hashing strings to avoid the Strcmp if there are too many events.
		if (Existing == InString || FCString::Strcmp(Existing, InString) == 0)
		{
			return false;
		}
	}
	InOutArray.Add(InString);
	return true;
}

FObjectTrackingProvider::FObjectTrackingProvider(TraceServices::IAnalysisSession& InSession)
	: Session(InSession)
{
}

namespace
{
	// Page sizes (in items) for the session-allocated paged arrays. Updates are high-volume; events are sparse.
	constexpr uint64 ObjectUpdatesPageSize = 4096;
	constexpr uint64 ObjectEventsPageSize = 256;
}

TraceServices::TPagedArray<FTrackedObjectUpdate>& FObjectTrackingProvider::GetOrCreateUpdates(uint64 InWorldId)
{
	TUniquePtr<TraceServices::TPagedArray<FTrackedObjectUpdate>>& Ptr = ObjectUpdatesPerWorld.FindOrAdd(InWorldId);
	if (!Ptr.IsValid())
	{
		Ptr = MakeUnique<TraceServices::TPagedArray<FTrackedObjectUpdate>>(Session.GetLinearAllocator(), ObjectUpdatesPageSize);
	}
	return *Ptr;
}

TraceServices::TPagedArray<FTrackedObjectEvent>& FObjectTrackingProvider::GetOrCreateEvents(uint64 InWorldId)
{
	TUniquePtr<TraceServices::TPagedArray<FTrackedObjectEvent>>& Ptr = ObjectEventsPerWorld.FindOrAdd(InWorldId);
	if (!Ptr.IsValid())
	{
		Ptr = MakeUnique<TraceServices::TPagedArray<FTrackedObjectEvent>>(Session.GetLinearAllocator(), ObjectEventsPageSize);
	}
	return *Ptr;
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Ingest
////////////////////////////////////////////////////////////////////////////////////////////////////

void FObjectTrackingProvider::AppendWorldStart(uint64 InWorldId, const TCHAR* InMapName, EObjectTrackingNetMode InNetMode, double InTimestamp)
{
	Session.WriteAccessCheck();

	FWorldRecord& World = Worlds.FindOrAdd(InWorldId);
	World.Info.WorldId = InWorldId;
	World.Info.MapName = InMapName;
	World.Info.NetMode = InNetMode;

	// Open a new activity span unless one is already open
	if (World.Spans.Num() == 0 || World.Spans.Last().End != TNumericLimits<double>::Max())
	{
		FActiveSpan& Span = World.Spans.AddDefaulted_GetRef();
		Span.Start = InTimestamp;
		Span.End = TNumericLimits<double>::Max();
	}

	++ChangeSerial;
}

void FObjectTrackingProvider::AppendWorldEnd(uint64 InWorldId, double InTimestamp)
{
	Session.WriteAccessCheck();

	if (FWorldRecord* World = Worlds.Find(InWorldId))
	{
		// Close the open world span so the world doesn't read as active past its end / a channel toggle-off.
		if (World->Spans.Num() > 0 && World->Spans.Last().End == TNumericLimits<double>::Max())
		{
			World->Spans.Last().End = InTimestamp;
		}

		// Close any object spans still open at world end so an object never reads as active past its world's lifetime.
		if (TMap<uint64, FObjectRecord>* Objects = ObjectsPerWorld.Find(InWorldId))
		{
			for (TPair<uint64, FObjectRecord>& Pair : *Objects)
			{
				FObjectRecord& Record = Pair.Value;
				if (Record.Spans.Num() > 0 && Record.Spans.Last().End == TNumericLimits<double>::Max())
				{
					Record.Spans.Last().End = InTimestamp;
				}
			}
		}

		// Like a deactivation: the runtime forgets property values when the channel turns off, so they are unknown until set again.
		ClearAllObjectProperties(InWorldId, InTimestamp);

		++ChangeSerial;
	}
}

void FObjectTrackingProvider::AppendObjectDescription(uint64 InWorldId, uint64 InObjectId, const TCHAR* InName, const TCHAR* InCategory)
{
	Session.WriteAccessCheck();

	TMap<uint64, FObjectRecord>& Objects = ObjectsPerWorld.FindOrAdd(InWorldId);
	FObjectRecord& Record = Objects.FindOrAdd(InObjectId);
	Record.Info.Id = InObjectId;
	Record.Info.Name = InName;
	Record.Info.Category = InCategory;

	if (AddDistinctString(Categories, InCategory))
	{
		++FilterSetSerial;
	}

	++ChangeSerial;
}

void FObjectTrackingProvider::AppendObjectUpdate(uint64 InWorldId, double InTimestamp, uint64 InObjectId, FVector InLocation)
{
	Session.WriteAccessCheck();

	TMap<uint64, FObjectRecord>* Objects = ObjectsPerWorld.Find(InWorldId);
	FObjectRecord* Record = Objects ? Objects->Find(InObjectId) : nullptr;
	if (!Record)
	{
		return; // This can happen on capture start if a location got pushed before identities were emitted
	}

	// Open a new active span if the object has none open (first update, or reactivation after a deactivation).
	if (Record->Spans.Num() == 0 || Record->Spans.Last().End != TNumericLimits<double>::Max())
	{
		FActiveSpan& Span = Record->Spans.AddDefaulted_GetRef();
		Span.Start = InTimestamp;
		Span.End = TNumericLimits<double>::Max();
	}

	TraceServices::TPagedArray<FTrackedObjectUpdate>& Updates = GetOrCreateUpdates(InWorldId);
	checkSlow(Updates.Num() == 0 || Updates[Updates.Num() - 1].Timestamp <= InTimestamp);
	FTrackedObjectUpdate& Update = Updates.PushBack();
	Update.ObjectId = InObjectId;
	Update.Timestamp = InTimestamp;
	Update.Location = InLocation;

	TMap<uint64, TArray<uint64> >& ObjectToUpdates = ObjectToUpdatesPerWorld.FindOrAdd(InWorldId);
	TArray<uint64>& Indices = ObjectToUpdates.FindOrAdd(InObjectId);
	Indices.Add(Updates.Num() - 1);

	++ChangeSerial;
}

void FObjectTrackingProvider::AppendObjectEvent(uint64 InWorldId, double InTimestamp, uint64 InObjectId, const TCHAR* InEventName, FVector InLocation)
{
	Session.WriteAccessCheck();

	TraceServices::TPagedArray<FTrackedObjectEvent>& Events = GetOrCreateEvents(InWorldId);
	checkSlow(Events.Num() == 0 || Events[Events.Num() - 1].Timestamp <= InTimestamp);
	FTrackedObjectEvent& Event = Events.PushBack();
	Event.ObjectId = InObjectId;
	Event.Timestamp = InTimestamp;
	Event.Name = InEventName;
	Event.Location = InLocation;

	if (AddDistinctString(EventTypes, InEventName))
	{
		++FilterSetSerial;
	}

	++ChangeSerial;
}

void FObjectTrackingProvider::AppendObjectDeactivation(uint64 InWorldId, double InTimestamp, uint64 InObjectId)
{
	Session.WriteAccessCheck();

	if (TMap<uint64, FObjectRecord>* Objects = ObjectsPerWorld.Find(InWorldId))
	{
		if (FObjectRecord* Record = Objects->Find(InObjectId))
		{
			if (Record->Spans.Num() > 0 && Record->Spans.Last().End == TNumericLimits<double>::Max())
			{
				Record->Spans.Last().End = InTimestamp;
				++ChangeSerial;
			}
		}
	}

	// The runtime forgets an unregistered object's properties, so they are unknown until set again if it comes back
	// (e.g. the actor tracker stops then resumes tracking a live actor).
	ClearObjectProperties(InWorldId, InTimestamp, InObjectId);
}

void FObjectTrackingProvider::AppendObjectProperty(uint64 InWorldId, double InTimestamp, uint64 InObjectId, const TCHAR* InKey, const TCHAR* InValue)
{
	Session.WriteAccessCheck();

	// Keys and values are interned session strings (see the analyzer), so equal strings share the same pointer.
	TArray<FPropertyTimeline>& Timelines = ObjectPropertiesPerWorld.FindOrAdd(InWorldId).FindOrAdd(InObjectId);
	FPropertyTimeline* Timeline = Timelines.FindByPredicate([InKey](const FPropertyTimeline& Candidate) { return Candidate.Key == InKey; });
	if (!Timeline)
	{
		Timeline = &Timelines.AddDefaulted_GetRef();
		Timeline->Key = InKey;
	}

	checkSlow(Timeline->Changes.Num() == 0 || Timeline->Changes.Last().Timestamp <= InTimestamp);
	FPropertyChange& Change = Timeline->Changes.AddDefaulted_GetRef();
	Change.Timestamp = InTimestamp;
	Change.Value = InValue;

	FPropertyKeyValues* KeyValues = PropertyKeyValues.FindByPredicate(
		[InKey](const FPropertyKeyValues& Candidate) { return Candidate.Key == InKey; });
	if (!KeyValues)
	{
		KeyValues = &PropertyKeyValues.AddDefaulted_GetRef();
		KeyValues->Key = InKey;
		++FilterSetSerial;
	}

	// Few values per filterable key, and they change rarely: a linear search on the interned pointers is enough.
	if (InValue && !KeyValues->bTooManyValues && !KeyValues->Values.Contains(InValue))
	{
		if (KeyValues->Values.Num() >= MaxFilterableValuesPerKey)
		{
			// Not useful as a filter anymore. Stop tracking values so per-object values stay cheap to append.
			KeyValues->bTooManyValues = true;
			KeyValues->Values.Empty();
		}
		else
		{
			KeyValues->Values.Add(InValue);
		}
		++FilterSetSerial;
	}

	++ChangeSerial;
}

void FObjectTrackingProvider::ClearAllObjectProperties(uint64 InWorldId, double InTimestamp)
{
	if (TMap<uint64, TArray<FPropertyTimeline>>* ObjectsProperties = ObjectPropertiesPerWorld.Find(InWorldId))
	{
		for (TPair<uint64, TArray<FPropertyTimeline>>& ObjectPair : *ObjectsProperties)
		{
			ClearPropertyTimelines(ObjectPair.Value, InTimestamp);
		}
	}
}

void FObjectTrackingProvider::ClearObjectProperties(uint64 InWorldId, double InTimestamp, uint64 InObjectId)
{
	TMap<uint64, TArray<FPropertyTimeline>>* ObjectsProperties = ObjectPropertiesPerWorld.Find(InWorldId);
	if (TArray<FPropertyTimeline>* Timelines = ObjectsProperties ? ObjectsProperties->Find(InObjectId) : nullptr)
	{
		ClearPropertyTimelines(*Timelines, InTimestamp);
	}
}

void FObjectTrackingProvider::ClearPropertyTimelines(TArray<FPropertyTimeline>& InOutTimelines, double InTimestamp)
{
	for (FPropertyTimeline& Timeline : InOutTimelines)
	{
		if (Timeline.Changes.Num() > 0 && Timeline.Changes.Last().Value)
		{
			// Value defaults to nullptr: cleared.
			Timeline.Changes.AddDefaulted_GetRef().Timestamp = InTimestamp;
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Query
////////////////////////////////////////////////////////////////////////////////////////////////////

uint32 FObjectTrackingProvider::GetChangeSerial() const
{
	Session.ReadAccessCheck();
	return ChangeSerial;
}

uint32 FObjectTrackingProvider::GetFilterSetSerial() const
{
	Session.ReadAccessCheck();
	return FilterSetSerial;
}

uint32 FObjectTrackingProvider::GetWorldCount() const
{
	Session.ReadAccessCheck();
	return Worlds.Num();
}

void FObjectTrackingProvider::EnumerateWorlds(TFunctionRef<void(const FObjectTrackingWorldInfo&)> InCallback) const
{
	Session.ReadAccessCheck();
	for (const TPair<uint64, FWorldRecord>& Pair : Worlds)
	{
		InCallback(Pair.Value.Info);
	}
}

void FObjectTrackingProvider::EnumerateWorldsAtTime(double InTime, TFunctionRef<void(const FObjectTrackingWorldInfo&)> InCallback) const
{
	Session.ReadAccessCheck();
	for (const TPair<uint64, FWorldRecord>& Pair : Worlds)
	{
		const FWorldRecord& World = Pair.Value;
		for (const FActiveSpan& Span : World.Spans)
		{
			if (Span.Start <= InTime && InTime <= Span.End)
			{
				InCallback(World.Info);
				break;
			}
		}
	}
}

bool FObjectTrackingProvider::ReadWorld(uint64 InWorldId, TFunctionRef<void(const FObjectTrackingWorldInfo&)> InCallback) const
{
	Session.ReadAccessCheck();
	if (const FWorldRecord* World = Worlds.Find(InWorldId))
	{
		InCallback(World->Info);
		return true;
	}
	return false;
}

void FObjectTrackingProvider::EnumerateObjects(uint64 InWorldId, TFunctionRef<void(const FTrackedObjectInfo&)> InCallback) const
{
	Session.ReadAccessCheck();
	if (const TMap<uint64, FObjectRecord>* Objects = ObjectsPerWorld.Find(InWorldId))
	{
		for (const TPair<uint64, FObjectRecord>& Pair : *Objects)
		{
			InCallback(Pair.Value.Info);
		}
	}
}

void FObjectTrackingProvider::EnumerateObjectsAtTime(uint64 InWorldId, double InTime, TFunctionRef<void(const FTrackedObjectInfo&)> InCallback) const
{
	Session.ReadAccessCheck();
	if (const TMap<uint64, FObjectRecord>* Objects = ObjectsPerWorld.Find(InWorldId))
	{
		for (const TPair<uint64, FObjectRecord>& Pair : *Objects)
		{
			const FObjectRecord& Record = Pair.Value;
			for (const FActiveSpan& Span : Record.Spans)
			{
				if (Span.Start <= InTime && InTime <= Span.End)
				{
					InCallback(Record.Info);
					break;
				}
			}
		}
	}
}

bool FObjectTrackingProvider::ReadObjectAtTime(uint64 InWorldId, uint64 InObjectId, double InTime, TFunctionRef<void(const FTrackedObjectInfo&)> InCallback) const
{
	Session.ReadAccessCheck();
	if (const TMap<uint64, FObjectRecord>* Objects = ObjectsPerWorld.Find(InWorldId))
	{
		if (const FObjectRecord* Record = Objects->Find(InObjectId))
		{
			for (const FActiveSpan& Span : Record->Spans)
			{
				if (Span.Start <= InTime && InTime <= Span.End)
				{
					InCallback(Record->Info);
					return true;
				}
			}
		}
	}
	return false;
}

void FObjectTrackingProvider::EnumerateObjectUpdates(uint64 InWorldId, uint64 InObjectId, double InStartTime, double InEndTime, TFunctionRef<void(const FTrackedObjectUpdate&)> InCallback) const
{
	Session.ReadAccessCheck();

	const TUniquePtr<TraceServices::TPagedArray<FTrackedObjectUpdate>>* AllUpdatesPtr = ObjectUpdatesPerWorld.Find(InWorldId);
	const TMap<uint64, TArray<uint64> >* ObjectToUpdatesPtr = ObjectToUpdatesPerWorld.Find(InWorldId);
	if (!AllUpdatesPtr || !AllUpdatesPtr->IsValid() || !ObjectToUpdatesPtr)
	{
		return;
	}

	const TArray<uint64>* IndicesPtr = ObjectToUpdatesPtr->Find(InObjectId);
	if (!IndicesPtr)
	{
		return;
	}

	const TraceServices::TPagedArray<FTrackedObjectUpdate>& AllUpdates = **AllUpdatesPtr;
	const TArray<uint64>& Indices = *IndicesPtr;

	// Binary-search over the contiguous per-object index list; the projection indexes into the paged array.
	const int32 StartIndex = Algo::LowerBoundBy(Indices, InStartTime, [&AllUpdates](uint64 Index) { return AllUpdates[Index].Timestamp; });

	for (int32 Index = StartIndex; Index < Indices.Num() && AllUpdates[Indices[Index]].Timestamp <= InEndTime; ++Index)
	{
		InCallback(AllUpdates[Indices[Index]]);
	}
}

TOptional<FVector> FObjectTrackingProvider::GetObjectLocationAtTime(uint64 InWorldId, uint64 InObjectId, double InTime) const
{
	Session.ReadAccessCheck();

	const TUniquePtr<TraceServices::TPagedArray<FTrackedObjectUpdate>>* AllUpdatesPtr = ObjectUpdatesPerWorld.Find(InWorldId);
	const TMap<uint64, TArray<uint64> >* ObjectToUpdatesPtr = ObjectToUpdatesPerWorld.Find(InWorldId);
	if (!AllUpdatesPtr || !AllUpdatesPtr->IsValid() || !ObjectToUpdatesPtr)
	{
		return {};
	}

	const TArray<uint64>* IndicesPtr = ObjectToUpdatesPtr->Find(InObjectId);
	if (!IndicesPtr)
	{
		return {};
	}

	const TraceServices::TPagedArray<FTrackedObjectUpdate>& AllUpdates = **AllUpdatesPtr;
	const TArray<uint64>& Indices = *IndicesPtr;

	const int32 UpdateIndex = Algo::UpperBoundBy(Indices, InTime, [&AllUpdates](uint64 Index) { return AllUpdates[Index].Timestamp; });
	if (UpdateIndex > 0)
	{
		return AllUpdates[Indices[UpdateIndex - 1]].Location;
	}
	return {};
}

void FObjectTrackingProvider::EnumerateCategories(TFunctionRef<void(const TCHAR*)> InCallback) const
{
	Session.ReadAccessCheck();
	for (const TCHAR* Category : Categories)
	{
		InCallback(Category);
	}
}

void FObjectTrackingProvider::EnumerateEventTypes(TFunctionRef<void(const TCHAR*)> InCallback) const
{
	Session.ReadAccessCheck();
	for (const TCHAR* EventType : EventTypes)
	{
		InCallback(EventType);
	}
}

void FObjectTrackingProvider::EnumerateEventsInRange(uint64 InWorldId, double InStartTime, double InEndTime, TFunctionRef<void(const FTrackedObjectEvent&)> InCallback) const
{
	Session.ReadAccessCheck();

	const TUniquePtr<TraceServices::TPagedArray<FTrackedObjectEvent>>* EventsPtr = ObjectEventsPerWorld.Find(InWorldId);
	if (!EventsPtr || !EventsPtr->IsValid())
	{
		return;
	}

	const TraceServices::TPagedArray<FTrackedObjectEvent>& Events = **EventsPtr;
	const uint64 NumEvents = Events.Num();

	// First event with Timestamp >= InStartTime; the array is time-sorted on append.
	const uint64 StartIndex = TraceServices::PagedArrayAlgo::LowerBoundBy(Events, InStartTime, [](const FTrackedObjectEvent& Event) { return Event.Timestamp; });

	for (uint64 Index = StartIndex; Index < NumEvents && Events[Index].Timestamp <= InEndTime; ++Index)
	{
		InCallback(Events[Index]);
	}
}

void FObjectTrackingProvider::EnumerateObjectPropertiesAtTime(uint64 InWorldId, uint64 InObjectId, double InTime,
	TFunctionRef<void(const FTrackedObjectProperty&)> InCallback) const
{
	Session.ReadAccessCheck();

	const TMap<uint64, TArray<FPropertyTimeline>>* ObjectsProperties = ObjectPropertiesPerWorld.Find(InWorldId);
	const TArray<FPropertyTimeline>* Timelines = ObjectsProperties ? ObjectsProperties->Find(InObjectId) : nullptr;
	if (!Timelines)
	{
		return;
	}

	for (const FPropertyTimeline& Timeline : *Timelines)
	{
		const int32 ChangeIndex = Algo::UpperBoundBy(Timeline.Changes, InTime, [](const FPropertyChange& Change) { return Change.Timestamp; });
		if (ChangeIndex == 0)
		{
			continue; // Not set yet at InTime
		}

		const FPropertyChange& Change = Timeline.Changes[ChangeIndex - 1];
		if (!Change.Value)
		{
			continue; // Cleared
		}

		FTrackedObjectProperty Property;
		Property.Key = Timeline.Key;
		Property.Value = Change.Value;
		InCallback(Property);
	}
}

void FObjectTrackingProvider::EnumeratePropertyKeys(TFunctionRef<void(const TCHAR*, TConstArrayView<const TCHAR*>, bool)> InCallback) const
{
	Session.ReadAccessCheck();
	for (const FPropertyKeyValues& KeyValues : PropertyKeyValues)
	{
		InCallback(KeyValues.Key, KeyValues.Values, KeyValues.bTooManyValues);
	}
}
