// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassEntityEventCache.h"

#include "Common/ProviderLock.h"
#include "Misc/ScopeRWLock.h"
#include "TraceServices/Model/AnalysisSession.h"
#include "TraceServices/Model/Frames.h"

namespace UE::Mass::Trace
{

void FEntityEventCache::Update(
	const IMassTraceProvider& Provider,
	const TraceServices::IAnalysisSession& Session)
{
	{
		TraceServices::FProviderReadScopeLock ReadLock(Provider);
		const uint64 CurrentCounter = Provider.GetUpdateCounter();
		if (CurrentCounter == LastUpdateCounter)
		{
			return;
		}
		LastUpdateCounter = CurrentCounter;

		FWriteScopeLock WriteLock(CacheLock);
		EntityEvents.Reset();
		ArchetypeEntities.Reset();
		ActiveArchetypeIds.Reset();

		const uint64 TotalEvents = Provider.GetEntityEventCount();
		if (TotalEvents == 0)
		{
			return;
		}

		Provider.EnumerateEntityEvents(0, TotalEvents,
			[this](const FEntityEventRecord& Record, uint64 /*EventIndex*/)
			{
				FCachedEntityEventRecord& CachedRecord = EntityEvents.FindOrAdd(Record.Entity).AddDefaulted_GetRef();
				static_cast<FEntityEventRecord&>(CachedRecord) = Record;
				ArchetypeEntities.FindOrAdd(Record.ArchetypeID).Add(Record.Entity);
				ActiveArchetypeIds.Add(Record.ArchetypeID);
			});
	}

	ConvertTimesToRecordingTime(Session);

	// Sort each entity's events by time so consumers can rely on ascending order
	// (e.g. early-exit in ResolveArchetypesAtScrubTime).
	{
		FWriteScopeLock WriteLock(CacheLock);
		for (TPair<uint64, TArray<FCachedEntityEventRecord>>& Pair : EntityEvents)
		{
			Pair.Value.Sort([](const FCachedEntityEventRecord& A, const FCachedEntityEventRecord& B)
			{
				return A.Time < B.Time;
			});
		}
	}
}

void FEntityEventCache::ConvertTimesToRecordingTime(const TraceServices::IAnalysisSession& Session)
{
	TraceServices::FAnalysisSessionReadScope SessionReadScope(Session);
	const TraceServices::IFrameProvider& FrameProvider = TraceServices::ReadFrameProvider(Session);

	// Pass 1: resolve frame indices while Event.Time is still in ProfileTime space.
	for (TPair<uint64, TArray<FCachedEntityEventRecord>>& Pair : EntityEvents)
	{
		for (FCachedEntityEventRecord& Event : Pair.Value)
		{
			Event.FrameIndex = FrameProvider.GetFrameNumberForTimestamp(TraceFrameType_Game, Event.Time);
		}
	}

	// Pass 2: normalize event times relative to the first frame's start time.
	const uint64 FrameCount = FrameProvider.GetFrameCount(TraceFrameType_Game);
	if (FrameCount == 0)
	{
		return;
	}

	const TraceServices::FFrame* FirstFrame = FrameProvider.GetFrame(TraceFrameType_Game, 0);
	if (!FirstFrame)
	{
		return;
	}

	const double ProfileStart = FirstFrame->StartTime;
	for (TPair<uint64, TArray<FCachedEntityEventRecord>>& Pair : EntityEvents)
	{
		for (FCachedEntityEventRecord& Event : Pair.Value)
		{
			Event.Time -= ProfileStart;
		}
	}
}

TConstArrayView<FEntityEventCache::FCachedEntityEventRecord> FEntityEventCache::GetEntityEvents(const uint64 EntityId) const
{
	FReadScopeLock ReadLock(CacheLock);
	if (const TArray<FCachedEntityEventRecord>* Events = EntityEvents.Find(EntityId))
	{
		return MakeArrayView(*Events);
	}
	return {};
}

const TSet<uint64>* FEntityEventCache::GetEntitiesForArchetype(const uint64 ArchetypeId) const
{
	FReadScopeLock ReadLock(CacheLock);
	return ArchetypeEntities.Find(ArchetypeId);
}

} // namespace UE::Mass::Trace
