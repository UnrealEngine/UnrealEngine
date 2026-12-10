// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "Misc/Optional.h"
#include "Misc/ScopeRWLock.h"
#include "Templates/SharedPointer.h"
#include "Trace/MassTraceTypes.h"

namespace TraceServices
{
class IAnalysisSession;
}

namespace UE::Mass::Trace
{
class IMassTraceProvider;
/**
 * Caches entity events indexed by entity and archetype for efficient sub-track querying.
 * The IMassTraceProvider only offers sequential enumeration, so this cache builds
 * per-entity and per-archetype indices to avoid O(N) scans in every sub-track update.
 * Updates are incremental: only events appended since the previous update are indexed.
 */
class FEntityEventCache
{
public:
	/** Extended event record with frame index resolved at cache build time. */
	struct FCachedEntityEventRecord : FEntityEventRecord
	{
		/** Game frame index this event belongs to. Events in the same frame share the same index. */
		uint32 FrameIndex = 0;
	};

	/**
	 * Indexes the events the provider appended since the previous call.
	 * Falls back to a full rebuild for a new analysis session, or when the provider holds fewer events than last seen.
	 * Indexes nothing before the first game frame is analyzed.
	 * Afterwards it indexes the leading run of new events that precede the newest analyzed game frame start,
	 * or all of them once analysis is complete.
	 */
	void Update(const IMassTraceProvider& Provider,
		const TSharedRef<const TraceServices::IAnalysisSession>& Session);

	/** Get all events for a specific entity. Returns empty array if entity not found. */
	TConstArrayView<FCachedEntityEventRecord> GetEntityEvents(uint64 EntityId) const;

	/** Get all entity IDs that have events referencing a specific archetype. */
	const TSet<uint64>* GetEntitiesForArchetype(uint64 ArchetypeId) const;

	/** Get all archetype IDs that appear in the event data. */
	const TSet<uint64>& GetActiveArchetypeIds() const
	{
		FReadScopeLock ReadLock(CacheLock);
		return ActiveArchetypeIds;
	}

	/** @return a value that changes whenever Update indexes new events or drops the indices. */
	uint64 GetVersion() const
	{
		FReadScopeLock ReadLock(CacheLock);
		return Version;
	}

	/** Whether any data has been cached. */
	bool HasData() const
	{
		FReadScopeLock ReadLock(CacheLock);
		return EntityEvents.Num() > 0;
	}

private:
	/**
	 * Entity id to the index of its first event appended by the current Update.
	 * Time conversion visits only that tail, and sorting visits only the entities listed here.
	 */
	using FAppendedRanges = TMap<uint64, int32>;

	/**
	 * Resolves frame indices from ProfileTime and puts Event.Time in ElapsedTime (recording time) space,
	 * for the events appended by the current Update only.
	 * New traces already carry ElapsedTime from emission.
	 * Old traces lacking the RecordingTime field have Time == ProfileTime,
	 * and are normalized against FirstGameFrameStartTime as a backward-compatibility fallback.
	 */
	void ConvertTimesToRecordingTime(const TraceServices::IAnalysisSession& Session, const FAppendedRanges& AppendedRanges);

	/** Entity ID -> array of events, sorted by ascending ProfileTime after Update() */
	TMap<uint64, TArray<FCachedEntityEventRecord>> EntityEvents;

	/** Archetype ID -> set of entity IDs that reference it */
	TMap<uint64, TSet<uint64>> ArchetypeEntities;

	/** All archetype IDs that appear in the event data */
	TSet<uint64> ActiveArchetypeIds;

	/** Last seen update counter from the provider */
	uint64 LastUpdateCounter = 0;

	/** Number of provider events already indexed, so the next Update enumerates only the events past it. */
	uint64 IndexedEventCount = 0;

	/** Session the indices were built from, which expires with it so a later session never matches. */
	TWeakPtr<const TraceServices::IAnalysisSession> IndexedSession;

	/**
	 * Indexing bound of the previous Update, the newest frame start or the double maximum once analysis completed.
	 * A change in it makes the next Update enumerate the pending events again.
	 */
	double LastIndexBeforeTime = -1.0;

	/** Advanced whenever the indices change, see GetVersion(). */
	uint64 Version = 0;

	/**
	 * Start time of the session's first game frame, which old-trace event times are normalized against.
	 * Unset until analysis reaches it.
	 */
	TOptional<double> FirstGameFrameStartTime;

	/** Protects the indices from concurrent readers, while Update itself only runs on the game thread. */
	mutable FRWLock CacheLock;
};
} // namespace UE::Mass::Trace
