// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavMesh/NavMeshDirtyStats.h"

#include "Containers/Array.h"

#include "AI/Navigation/NavigationDirtyArea.h"
#include "AI/Navigation/NavigationElement.h"
#include "Algo/Sort.h"
#include "CoreGlobals.h"
#include "Engine/World.h"
#include "EntityCommonFragments.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Mass/EntityHandle.h"
#include "Mass/EntityManager.h"
#include "MassEntitySubsystem.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Optional.h"
#include "NavigationDirtyAreasController.h"
#include "NavigationInsightsRuntimePrivate.h"
#include "Templates/Atomic.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/Class.h"

#include <atomic>

#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/NavigationDirtyStatsTestAccess.inl"
#endif

namespace UE::Navigation
{
	/**
	 * Shared by every navmesh and every collection run, so a sequence never repeats in one process. Readers that key
	 * dirty requests by navmesh and sequence therefore cannot merge a request of a later recording into an earlier one.
	 * Zero is never issued; readers treat it as "no request".
	 */
	static std::atomic<uint64> NextDirtySequence{1};
	static TAtomic<bool> bNavMeshDirtyStatsRequested(false);
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
	static int32 GNavMeshDirtyStats = 0;
	static void PublishNavMeshDirtyStatsEnabled(IConsoleVariable* Variable);

	static FAutoConsoleVariableRef CVarNavMeshDirtyStats(
		TEXT("ai.debug.nav.DirtyStats"), GNavMeshDirtyStats,
		TEXT("Collect navmesh dirty source and rebuild statistics."),
		FConsoleVariableDelegate::CreateStatic(&PublishNavMeshDirtyStatsEnabled), ECVF_Default);

	static void PublishNavMeshDirtyStatsEnabled(IConsoleVariable* Variable)
	{
		bNavMeshDirtyStatsRequested.Store(
			Variable->GetInt() != 0, EMemoryOrder::Relaxed);
		RequestNavigationInsightsGateUpdate();
	}
#endif

	void InitializeNavMeshDirtyStatsRequest()
	{
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
		if (IConsoleVariable* const Variable = IConsoleManager::Get().FindConsoleVariable(TEXT("ai.debug.nav.DirtyStats")))
		{
			bNavMeshDirtyStatsRequested.Store(Variable->GetInt() != 0, EMemoryOrder::Relaxed);
		}
#endif
	}

	bool IsNavigationInsightsCollectionRequested()
	{
		return IsNavigationInsightsEnabled() && bNavMeshDirtyStatsRequested.Load(EMemoryOrder::Relaxed);
	}

	bool IsNavMeshDirtyStatsEnabled()
	{
		return IsNavigationInsightsActive();
	}

	/**
	 * Mass entity elements are owned by the entity subsystem; the Verse entity is the object that names them. An entity
	 * without a live Verse entity has no object of its own, so it returns null rather than the subsystem every entity shares.
	 */
	static const UObject* GetNavigationSourceObject(const FNavigationElement& Element)
	{
		const UObject* const Owner = Element.GetWeakUObject().Get();
		const UMassEntitySubsystem* const Subsystem = Cast<UMassEntitySubsystem>(Owner);
		if (!Subsystem)
		{
			return Owner;
		}

		const FMassEntityManager& EntityManager = Subsystem->GetEntityManager();
		const FMassEntityHandle Handle = FMassEntityHandle::FromNumber(Element.GetHandle().GetSubElementId());
		if (!EntityManager.IsEntityValid(Handle))
		{
			return nullptr;
		}

		const FVerseEntityFragment* const Fragment = EntityManager.GetFragmentDataPtr<FVerseEntityFragment>(Handle);
		// GetEntity() is not exported from the Entity module; the weak pointer is public.
		return Fragment ? Fragment->Entity.Get() : nullptr;
	}

	/**
	 * Returns whether the element's source was created at runtime, or unset when its source object is gone. Live Mass
	 * entities without a Verse entity fragment only exist at runtime; invalid handles return unset to preserve cached state.
	 */
	static TOptional<bool> IsSourceSpawnedAtRuntime(const FNavigationElement& Element, const UObject* SourceObject)
	{
		if (!SourceObject)
		{
			const UMassEntitySubsystem* const Subsystem = Cast<UMassEntitySubsystem>(Element.GetWeakUObject().Get());
			if (!Subsystem)
			{
				return {};
			}

			const FMassEntityManager& EntityManager = Subsystem->GetEntityManager();
			const FMassEntityHandle Handle = FMassEntityHandle::FromNumber(Element.GetHandle().GetSubElementId());
			if (!EntityManager.IsEntityValid(Handle) || EntityManager.GetFragmentDataPtr<FVerseEntityFragment>(Handle))
			{
				return {};
			}

			const UWorld* const World = Subsystem->GetWorld();
			return World && World->IsGameWorld();
		}

		const AActor* const SourceActor = Cast<AActor>(SourceObject);
		const AActor* const Actor = SourceActor ? SourceActor : SourceObject->GetTypedOuter<AActor>();
		const UWorld* const World = SourceObject->GetWorld();
		return World && World->IsGameWorld()
			&& !SourceObject->HasAnyFlags(RF_WasLoaded)
			&& (!Actor || (!Actor->HasAnyFlags(RF_WasLoaded) && !Actor->IsNetStartupActor()));
	}

	const TCHAR* GetSourcelessDirtyAreaName(const int32 DirtyFlags)
	{
		return (DirtyFlags & static_cast<int32>(ENavigationDirtyFlag::NavigationBounds)) != 0
			? TEXT("navigation bounds change") : TEXT("unknown source");
	}

	/** Sourceless areas share one source per name, so bounds changes and unknown sources keep separate histories. */
	static FName GetSourcelessReason(const FNavigationDirtyArea& Area)
	{
		static const FName NavigationBoundsReason(TEXT("NavigationBounds"));
		return !Area.OptionalSourceElement && Area.HasFlag(ENavigationDirtyFlag::NavigationBounds) ? NavigationBoundsReason : NAME_None;
	}
}

void FNavMeshDirtyStatsCounts::Accumulate(const FNavMeshDirtyStatsCounts& Other)
{
	DirtyEvents += Other.DirtyEvents;
	TileMarks += Other.TileMarks;
}

void FNavMeshDirtyStats::RecordDirtyArea(
	const FNavigationDirtyArea& Area, const FNavMeshDirtyStatsCounts& Counts, double Now)
{
	if (Counts.TileMarks == 0)
	{
		return;
	}

	const FNavigationElement* const Element = Area.OptionalSourceElement.Get();
	const FSourceKey Key = {Element ? Element->GetHandle() : FNavigationElementHandle(), UE::Navigation::GetSourcelessReason(Area)};
	FSourceHistory* Source = Sources.Find(Key);
	if (!Source)
	{
		if (Sources.Num() == MaxSources)
		{
			FSourceKey OldestKey;
			double OldestTime = TNumericLimits<double>::Max();
			for (const TPair<FSourceKey, FSourceHistory>& Entry : Sources)
			{
				if (Entry.Value.LastSeen < OldestTime)
				{
					OldestKey = Entry.Key;
					OldestTime = Entry.Value.LastSeen;
				}
			}

			SourceIds.Remove(Sources.FindChecked(OldestKey).SourceId);
			Sources.Remove(OldestKey);
		}

		while (NextSourceId == 0 || SourceIds.Contains(NextSourceId))
		{
			++NextSourceId;
		}
		Source = &Sources.Add(Key);
		Source->SourceId = NextSourceId++;
		SourceIds.Add(Source->SourceId);
		if (Element)
		{
			const UObject* const Owner = UE::Navigation::GetNavigationSourceObject(*Element);
			// A Verse entity's object name identifies it; SourcePath keeps its full path.
			Source->Name = Owner && Cast<UMassEntitySubsystem>(Element->GetWeakUObject().Get()) ? Owner->GetName() : FString();
			const AActor* Actor = Cast<AActor>(Owner);
			if (!Actor && Owner)
			{
				Actor = Owner->GetTypedOuter<AActor>();
			}

			if (Source->Name.IsEmpty())
			{
				Source->Name = Actor ? Actor->GetActorNameOrLabel() :
					Owner ? Owner->GetClass()->GetName() : Element->GetName();
			}

		}
		else
		{
			Source->Name = UE::Navigation::GetSourcelessDirtyAreaName(static_cast<int32>(Area.Flags));
		}
	}

	const UObject* const SourceObject = Element ? UE::Navigation::GetNavigationSourceObject(*Element) : nullptr;
	if (SourceObject)
	{
		Source->SourcePath = SourceObject->GetPathName();
	}
	const TOptional<bool> bSpawnedAtRuntime = Element ? UE::Navigation::IsSourceSpawnedAtRuntime(*Element, SourceObject) : TOptional<bool>();
	if (bSpawnedAtRuntime.IsSet())
	{
		Source->bSpawnedAtRuntime = bSpawnedAtRuntime.GetValue();
	}
	Source->LastSeen = Now;
	Source->LastBounds = Area.Bounds;
	const int64 Epoch = FMath::FloorToInt64(Now / 5.);
	FSourceBucket& Bucket = Source->Buckets[Epoch % UE_ARRAY_COUNT(Source->Buckets)];
	if (Bucket.Epoch != Epoch)
	{
		Bucket = FSourceBucket();
		Bucket.Epoch = Epoch;
	}

	Bucket.Counts.Accumulate(Counts);

}

void FNavMeshDirtyStats::ResetTransientGeometry()
{
	RecentDirtyEvents.Empty();
	RetainedDirtyCoordinates = 0;
	RecentCompletedTiles.Empty();
	for (FQueueBucket& Bucket : QueueBuckets)
	{
		Bucket = FQueueBucket();
	}

	CompletionFrame = MAX_uint64;
	CompletedFrame = 0;
	BuildMillisecondsFrame = 0.;
}

void FNavMeshDirtyStats::RecordTileCompleted(double RegenMilliseconds)
{
	if (CompletionFrame != GFrameCounter)
	{
		CompletionFrame = GFrameCounter;
		CompletedFrame = 0;
		BuildMillisecondsFrame = 0.;
	}

	++CompletedFrame;
	BuildMillisecondsFrame += FMath::Max(RegenMilliseconds, 0.);
}

void FNavMeshDirtyStats::PruneRecentDirtyGeometry(double Now)
{
	RecentDirtyEvents.RemoveAll([this, Now](const FNavMeshDirtyDebugBox& Event)
	{
		if (Now - Event.Time >= RecentSeconds)
		{
			RetainedDirtyCoordinates -= static_cast<int64>(Event.MarkedTiles.Num()) + Event.RecordingMarkedTiles.Num();

			return true;
		}

		return false;
	});
}

const FNavMeshDirtyDebugBox& FNavMeshDirtyStats::RecordDirtyGeometry(
	const FNavigationDirtyArea& Area,
	double Now,
	TConstArrayView<FIntPoint> MarkedTiles,
	uint32 TileMarks)
{
	PruneRecentDirtyGeometry(Now);
	const int64 AddedCoordinates = static_cast<int64>(FMath::Min(MarkedTiles.Num(), MaxMarkedTilesPerEvent))
		+ (MarkedTiles.Num() > MaxMarkedTilesPerEvent ? MarkedTiles.Num() : 0);
	while (!RecentDirtyEvents.IsEmpty() && (RecentDirtyEvents.Num() >= MaxDirtyEvents
		|| RetainedDirtyCoordinates > MaxRetainedDirtyCoordinates - AddedCoordinates))
	{
		const FNavMeshDirtyDebugBox& Oldest = RecentDirtyEvents[0];
		RetainedDirtyCoordinates -= static_cast<int64>(Oldest.MarkedTiles.Num()) + Oldest.RecordingMarkedTiles.Num();
		RecentDirtyEvents.RemoveAt(0, 1, EAllowShrinking::No);
	}

	const FNavigationElement* const Element = Area.OptionalSourceElement.Get();
	const FSourceKey Key = {Element ? Element->GetHandle() : FNavigationElementHandle(), UE::Navigation::GetSourcelessReason(Area)};
	const FSourceHistory* const Source = Sources.Find(Key);
	FNavMeshDirtyDebugBox& Event = RecentDirtyEvents.AddDefaulted_GetRef();
	Event.Bounds = Area.Bounds;
	Event.SourceName = Source ? Source->Name.Left(96) : FString(UE::Navigation::GetSourcelessDirtyAreaName(static_cast<int32>(Area.Flags)));
	const UObject* const SourceObject = Element ? UE::Navigation::GetNavigationSourceObject(*Element) : nullptr;
	const TOptional<bool> bSpawnedAtRuntime = Element ? UE::Navigation::IsSourceSpawnedAtRuntime(*Element, SourceObject) : TOptional<bool>();
	Event.bSpawnedAtRuntime = bSpawnedAtRuntime.Get(Source && Source->bSpawnedAtRuntime);
	Event.SourcePath = SourceObject ? SourceObject->GetPathName() : Source ? Source->SourcePath : FString();
	Event.Flags = static_cast<int32>(Area.Flags);
	Event.Time = Now;
	Event.Sequence = UE::Navigation::NextDirtySequence.fetch_add(1, std::memory_order_relaxed);
	Event.TileMarks = TileMarks;
	Event.MarkedTiles.Append(MarkedTiles.GetData(), FMath::Min(MarkedTiles.Num(), MaxMarkedTilesPerEvent));
	if (MarkedTiles.Num() > MaxMarkedTilesPerEvent)
	{
		Event.RecordingMarkedTiles.Append(MarkedTiles.GetData(), MarkedTiles.Num());
	}
	RetainedDirtyCoordinates += AddedCoordinates;

	Event.bHasFittedBounds = true;

	return Event;
}

const FNavMeshDirtyDebugBox& FNavMeshDirtyStats::RecordCompletedGeometry(const FNavMeshDirtyDebugBox& Tile)
{
	RecentCompletedTiles.RemoveAll([&Tile](const FNavMeshDirtyDebugBox& Event)
	{
		return Tile.Time - Event.Time >= RecentSeconds;
	});
	if (RecentCompletedTiles.Num() >= MaxCompletedTiles)
	{
		RecentCompletedTiles.RemoveAt(0, 1, EAllowShrinking::No);
	}

	FNavMeshDirtyDebugBox& Completed = RecentCompletedTiles.AddDefaulted_GetRef();
	Completed.Bounds = Tile.Bounds;
	Completed.Tile = Tile.Tile;
	Completed.Time = Tile.Time;
	Completed.WorldTimeStamp = Tile.WorldTimeStamp;
	Completed.BuildMilliseconds = Tile.BuildMilliseconds;
	Completed.WaitMilliseconds = Tile.WaitMilliseconds;
	Completed.Sequence = UE::Navigation::NextDirtySequence.fetch_add(1, std::memory_order_relaxed);
	Completed.Kind = ENavMeshDirtyDebugBoxKind::RebuiltTile;
	Completed.bHasFittedBounds = Tile.bHasFittedBounds;

	return Completed;
}

void FNavMeshDirtyStats::RecordQueueSample(double Now, int32 QueueLength)
{
	PruneRecentDirtyGeometry(Now);
	const int64 Epoch = FMath::FloorToInt64(Now / 5.);
	FQueueBucket& Bucket = QueueBuckets[Epoch % UE_ARRAY_COUNT(QueueBuckets)];
	const FQueueBucket& Previous = QueueBuckets[(Epoch + UE_ARRAY_COUNT(QueueBuckets) - 1) % UE_ARRAY_COUNT(QueueBuckets)];
	Bucket.GrowingBuckets = Previous.Epoch >= 0 && Previous.Epoch == Epoch - 1 && QueueLength > Previous.Length
		? Previous.GrowingBuckets < MAX_int32 ? Previous.GrowingBuckets + 1 : MAX_int32 : 0;
	Bucket.Epoch = Epoch;
	Bucket.Length = QueueLength;
}

FNavMeshDirtyDebugSnapshot FNavMeshDirtyStats::GetDebugSnapshot(double Now, int32 MaxBoxes) const
{
	FNavMeshDirtyDebugSnapshot Snapshot;
	if (CompletionFrame == GFrameCounter)
	{
		Snapshot.CompletedFrame = CompletedFrame;
		Snapshot.BuildMillisecondsFrame = BuildMillisecondsFrame;
	}

	MaxBoxes = FMath::Clamp(MaxBoxes, 0, MaxDirtyEvents + MaxCompletedTiles);
	auto AppendEvents = [&Snapshot, Now](const TArray<FNavMeshDirtyDebugBox>& Events)
	{
		for (const FNavMeshDirtyDebugBox& Event : Events)
		{
			if (Now >= Event.Time && Now - Event.Time < RecentSeconds)
			{
				Snapshot.Boxes.Add(Event);
			}
		}
	};
	AppendEvents(RecentDirtyEvents);
	AppendEvents(RecentCompletedTiles);
	Algo::Sort(Snapshot.Boxes, [](const FNavMeshDirtyDebugBox& Left, const FNavMeshDirtyDebugBox& Right)
	{
		return Left.Sequence > Right.Sequence;
	});
	Snapshot.OmittedBoxes = FMath::Max(0, Snapshot.Boxes.Num() - MaxBoxes);
	Snapshot.Boxes.SetNum(FMath::Min(Snapshot.Boxes.Num(), MaxBoxes));
	const int64 Epoch = FMath::FloorToInt64(Now / 5.);
	const FQueueBucket& Bucket = QueueBuckets[Epoch % UE_ARRAY_COUNT(QueueBuckets)];
	Snapshot.QueueGrowingBuckets = Bucket.Epoch == Epoch ? Bucket.GrowingBuckets : 0;

	return Snapshot;
}

void FNavMeshDirtyStats::AddSourceRows(
	FNavMeshDirtyStatsWindow& Window, int64 Epoch, int32 NumBuckets, int32 MaxRows) const
{
	for (const TPair<FSourceKey, FSourceHistory>& Entry : Sources)
	{
		const FSourceHistory& Source = Entry.Value;
		FNavMeshDirtyStatsCounts Counts;
		for (const FSourceBucket& Bucket : Source.Buckets)
		{
			if (Bucket.Epoch >= 0 && Bucket.Epoch <= Epoch && Epoch - Bucket.Epoch < NumBuckets)
			{
				Counts.Accumulate(Bucket.Counts);
			}
		}

		if (Counts.DirtyEvents != 0)
		{
			FNavMeshDirtyStatsSource& Row = Window.Sources.AddDefaulted_GetRef();
			Row.Name = Source.Name;
			Row.SourcePath = Source.SourcePath;
			Row.bSpawnedAtRuntime = Source.bSpawnedAtRuntime;
			Row.SourceId = Source.SourceId;
			Row.Counts = Counts;
			Row.LastBounds = Source.LastBounds;
			for (const FSourceBucket& Bucket : Source.Buckets)
			{
				Row.ActiveBuckets60Seconds += Bucket.Epoch >= 0 && Bucket.Epoch <= Epoch &&
					Epoch - Bucket.Epoch < 12 && Bucket.Counts.DirtyEvents != 0 ? 1 : 0;
			}
		}
	}

	Algo::Sort(Window.Sources,
		[](const FNavMeshDirtyStatsSource& Left, const FNavMeshDirtyStatsSource& Right)
		{
			return Left.Counts.TileMarks != Right.Counts.TileMarks ?
				Left.Counts.TileMarks > Right.Counts.TileMarks : Left.Name < Right.Name;
		});

	Window.Sources.SetNum(FMath::Min(Window.Sources.Num(), FMath::Max(MaxRows, 0)));

}

FNavMeshDirtyStatsSnapshot FNavMeshDirtyStats::GetSnapshot(double Now, int32 MaxRows) const
{
	FNavMeshDirtyStatsSnapshot Snapshot;
	AddSourceRows(Snapshot.Last60Seconds, FMath::FloorToInt64(Now / 5.), 13, MaxRows);

	return Snapshot;
}
