// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavMesh/NavMeshDirtyDebug.h"


#include "AI/Navigation/NavigationBounds.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "Containers/Deque.h"
#include "Containers/Set.h"
#include "CoreGlobals.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AssertionMacros.h"
#include "Misc/StringBuilder.h"
#include "NavAreas/NavArea.h"
#include "NavigationData.h"
#include "NavigationInsightsRuntimePrivate.h"
#include "Templates/UniquePtr.h"
#include "NavigationSystem.h"
#include "NavigationSystemTypes.h"
#include "NavMesh/NavigationDebugRecordQueue.h"
#include "NavMesh/RecastNavMesh.h"
#include "ObjectTrace.h"
#include "Templates/TypeHash.h"
#include "Templates/UnrealTemplate.h"
#include "Trace/Config.h"
#include "Trace/Trace.h"
#include "Trace/Trace.inl"
#include "UObject/Class.h"

#if WITH_RECAST
#include "Detour/DetourNavMesh.h"
#endif

#include <atomic>

DEFINE_LOG_CATEGORY_STATIC(NavmeshDebug, Log, All);

#if (UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED) && OBJECT_TRACE_ENABLED
UE_TRACE_MINIMAL_CHANNEL_CUSTOM_DEFINE(NavigationEventsChannel, UE::Navigation::FNavigationInsightsChannel,
	"Records navigation state rows and metrics for the Rewind Debugger.", false);

UE_TRACE_MINIMAL_EVENT_BEGIN(NavigationTiles, Row)
	UE_TRACE_MINIMAL_EVENT_FIELD(double, RecordingTime)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, NavDataId)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint8, PayloadVersion)
	UE_TRACE_MINIMAL_EVENT_FIELD(UE::Trace::WideString, Text)
UE_TRACE_MINIMAL_EVENT_END()

UE_TRACE_MINIMAL_EVENT_BEGIN(NavigationTiles, Metrics)
	UE_TRACE_MINIMAL_EVENT_FIELD(double, RecordingTime)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, NavDataId)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint8, PayloadVersion)
	UE_TRACE_MINIMAL_EVENT_FIELD(double[], Values)
UE_TRACE_MINIMAL_EVENT_END()
#endif

namespace UE::Navigation
{
	static float GMetricsRate = 4.f;
	static float GBacklogSeconds = static_cast<float>(FNavigationDebugRecordQueue::MaximumAge);
	static int32 GRecordsPerFrame = 1024;
	static int32 GVerbose = 1;
	static int32 GBaseline = 1;
	static std::atomic<uint32> GResendGeneration{0};
	template <typename ValueType>
	static void ClampRecordingSetting(IConsoleVariable* Variable, ValueType* Value, ValueType Minimum, ValueType Maximum)
	{
		const ValueType Clamped = FMath::Clamp(*Value, Minimum, Maximum);
		if (*Value != Clamped)
		{
			// Update the console value too, so settings readback agrees with the effective limit.
			Variable->SetWithCurrentPriority(Clamped);
		}
	}

	static FAutoConsoleVariableRef CVarMetricsRate(
		TEXT("ai.debug.nav.Recording.MetricsRate"), GMetricsRate,
		TEXT("Navigation histogram samples per second per actor (0.1-60)."),
		FConsoleVariableDelegate::CreateStatic(&ClampRecordingSetting<float>, &GMetricsRate, 0.1f, 60.f), ECVF_Default);
	static FAutoConsoleVariableRef CVarBacklogSeconds(
		TEXT("ai.debug.nav.Recording.BacklogSeconds"), GBacklogSeconds,
		TEXT("Maximum age of postponed navigation records in seconds (0-60)."),
		FConsoleVariableDelegate::CreateStatic(&ClampRecordingSetting<float>, &GBacklogSeconds, 0.f, 60.f), ECVF_Default);
	static FAutoConsoleVariableRef CVarRecordsPerFrame(
		TEXT("ai.debug.nav.Recording.RecordsPerFrame"), GRecordsPerFrame,
		TEXT("Shared navigation recording allowance per game frame (1-1024), including polygon tiles."),
		FConsoleVariableDelegate::CreateStatic(&ClampRecordingSetting<int32>, &GRecordsPerFrame, 1, 1024), ECVF_Default);
	static FAutoConsoleVariableRef CVarVerbose(
		TEXT("ai.debug.nav.Recording.Verbose"), GVerbose,
		TEXT("Record tile, bounds, invoker and frame changes."),
		FConsoleVariableDelegate::CreateStatic(&ClampRecordingSetting<int32>, &GVerbose, 0, 1), ECVF_Default);
	static FAutoConsoleVariableRef CVarBaseline(
		TEXT("ai.debug.nav.Recording.Baseline"), GBaseline,
		TEXT("Record the current navigation state once when recording starts."),
		FConsoleVariableDelegate::CreateStatic(&ClampRecordingSetting<int32>, &GBaseline, 0, 1), ECVF_Default);
	static float GSlowTileBuildMilliseconds = 50.f;
	static FAutoConsoleVariableRef CVarSlowTileBuildMilliseconds(
		TEXT("ai.debug.nav.Recording.SlowTileBuildMilliseconds"), GSlowTileBuildMilliseconds,
		TEXT("Tile builds longer than this many milliseconds show as slow in the Rewind build-time timeline (0-60000)."),
		FConsoleVariableDelegate::CreateStatic(&ClampRecordingSetting<float>, &GSlowTileBuildMilliseconds, 0.f, 60000.f),
		ECVF_Default);

	static int32 GDirtyIssueActiveBuckets60Seconds = 10;
	static int32 GDirtyIssueQueueGrowingBuckets = 3;
	static float GDirtyIssueWaitMilliseconds = 5000.f;
	static int32 GDirtyIssueTileMarks = 64;

#if !UE_BUILD_SHIPPING
	static FAutoConsoleVariableRef CVarDirtyIssueActiveBuckets60Seconds(
		TEXT("ai.debug.nav.DirtyIssues.ActiveBuckets60Seconds"), GDirtyIssueActiveBuckets60Seconds,
		TEXT("Minimum active five-second source buckets out of 12 to report persistent dirtying."),
		ECVF_Cheat);
	static FAutoConsoleVariableRef CVarDirtyIssueQueueGrowingBuckets(
		TEXT("ai.debug.nav.DirtyIssues.QueueGrowingBuckets"), GDirtyIssueQueueGrowingBuckets,
		TEXT("Minimum consecutive growing queue buckets to report falling behind."), ECVF_Cheat);
	static FAutoConsoleVariableRef CVarDirtyIssueWaitMilliseconds(
		TEXT("ai.debug.nav.DirtyIssues.WaitMilliseconds"), GDirtyIssueWaitMilliseconds,
		TEXT("Tile wait must exceed this many milliseconds to report a slow update."), ECVF_Cheat);
	static FAutoConsoleVariableRef CVarDirtyIssueTileMarks(
		TEXT("ai.debug.nav.DirtyIssues.TileMarks"), GDirtyIssueTileMarks,
		TEXT("Dirty event tile marks must exceed this count to report a large area."), ECVF_Cheat);
#endif

	/** One tile row source: a state event whose layers are read when written, or one removed layer. */
	struct FPendingTileRow
	{
		FNavMeshDirtyDebugBox Event;
		double TimeStamp = 0.;
		uint64 Cycle = 0;
		/** Removed layer; INDEX_NONE removes the layerless placeholder row. */
		int32 RemovedLayer = INDEX_NONE;
		bool bRemoval = false;
		bool bBaseline = false;
		/** Rebuilt rows: the same frame queued the tile again, so a dirty request still waited when the build finished. */
		bool bRequeued = false;
	};

	struct FPendingTile
	{
		/** Event order; keep the latest completion and subsequent state, plus the latest removal per layer. */
		TArray<FPendingTileRow> Rows;
		TArray<FNavigationDebugRecord> PreparedRecords;
		int32 NextPreparedRecord = 0;
		bool bPreparedBaseline = false;
	};

	static uint64 RecordingGeneration = 0;

	struct FRecordingState
	{
		struct FInitialDirtyAreas
		{
			TSet<uint64> LiveSequences;
			bool bBaselineComplete = false;
		};
		TMap<TWeakObjectPtr<const ANavigationData>, FInitialDirtyAreas> InitialDirtyAreas;
		uint64 Generation = ++RecordingGeneration;
		bool bTilesRecording = false;
		uint32 ResendGeneration = 0;
#if WITH_DEV_AUTOMATION_TESTS
		TSharedPtr<uint8> TestLifetime;
#endif
		FNavigationDebugRecordQueue Backlog;
		/** Polygon records that expired unwritten; the owning recorder rolls back their tile hashes on its next tick. */
		TArray<TPair<TWeakObjectPtr<const ANavigationData>, FNavigationTileDebugRecord>> ExpiredPolygons;
		/** Unwritten tile rows; bounded by the tile count, so a tile-event burst replaces rows instead of dropping them. */
		TMap<TWeakObjectPtr<const ANavigationData>, TMap<FIntPoint, FPendingTile>> PendingTiles;
		/** Completions remain available until their own world's polygon collector consumes them. */
		TMap<TWeakObjectPtr<const ANavigationData>, TMap<FIntPoint, FNavMeshDirtyDebugBox>> PolygonCompletions;
		TMap<TWeakObjectPtr<const ANavigationData>, TDeque<FIntPoint>> PendingTileOrder;
		int32 NextPendingOwner = 0;
		uint64 PreparationFrame = MAX_uint64;
		int32 PreparedTiles = 0;
		/** Owners with a dropped state row; each is recorded again as new once the backlog has drained. */
		TSet<TWeakObjectPtr<const ANavigationData>> ResendOwners;
		uint64 BudgetFrame = MAX_uint64;
		int32 FrameRecords = 0;
		double ByteTokens = 0.;
		double LastBudgetTime = 0.;
	};

	static TUniquePtr<FRecordingState> ActiveRecording;
	static std::atomic<uint64> PublishedRecordingGeneration{0};
	static uint64 ActiveRecordingGeneration = MAX_uint64;
	static bool IsEventRecordingRequested();

	uint64 BeginNavigationDirtyDebugRecordingGeneration()
	{
		return PublishedRecordingGeneration.fetch_add(1, std::memory_order_acq_rel) + 1;
	}

	static void RefreshRecordingGeneration()
	{
		if (!IsNavigationInsightsEnabled())
		{
			return;
		}

		const uint64 Generation = PublishedRecordingGeneration.load(std::memory_order_acquire);
		if ((!ActiveRecording || ActiveRecordingGeneration != Generation)
			&& (IsNavigationTileDebugEnabled() || IsEventRecordingRequested()))
		{
			ActiveRecording = MakeUnique<FRecordingState>();
			ActiveRecordingGeneration = Generation;
		}
	}

	static FPendingTile& FindPendingTile(const ANavigationData& NavData, const FIntPoint& Coordinate)
	{
		TMap<FIntPoint, FPendingTile>& Tiles = ActiveRecording->PendingTiles.FindOrAdd(&NavData);
		if (!Tiles.Contains(Coordinate))
		{
			ActiveRecording->PendingTileOrder.FindOrAdd(&NavData).PushLast(Coordinate);
		}

		return Tiles.FindOrAdd(Coordinate);
	}

	bool IsNavigationEventsChannelEnabled()
	{
#if (UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED) && OBJECT_TRACE_ENABLED
		return UE_TRACE_MINIMAL_CHANNELEXPR_IS_ENABLED(NavigationEventsChannel);
#else
		return false;
#endif
	}

	void ToggleNavigationEventsChannel(bool bEnabled)
	{
#if (UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED) && OBJECT_TRACE_ENABLED
		UE::Trace::ToggleChannel(TEXT("NavigationEvents"), bEnabled);
#endif
	}

	static bool IsEventRecordingRequested()
	{
		return IsNavMeshDirtyStatsEnabled() && IsNavigationEventsChannelEnabled();
	}


#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/NavigationRecordingStorageTestAccess.inl"
#endif

	void StartNavigationDirtyDebugRecording()
	{
		PollNavigationDirtyDebugRecording();
	}

	void PollNavigationDirtyDebugRecording()
	{
		const bool bEnabled = IsNavigationInsightsEnabled();
		const bool bTilesRecording = bEnabled && IsNavigationTileDebugEnabled();
		if (!bEnabled || (!bTilesRecording && !IsEventRecordingRequested()))
		{
			StopNavigationDirtyDebugRecording();

			return;
		}

		const uint32 ResendGeneration = GResendGeneration.load(std::memory_order_relaxed);
		RefreshRecordingGeneration();
		if (!ActiveRecording)
		{
			return;
		}

		ActiveRecording->ResendGeneration = ResendGeneration;
		for (auto Initial = ActiveRecording->InitialDirtyAreas.CreateIterator(); Initial; ++Initial)
		{
			if (!Initial.Key().IsValid())
			{
				Initial.RemoveCurrent();
			}
		}

		if (ActiveRecording->bTilesRecording && !bTilesRecording)
		{
			ActiveRecording->Backlog.DiscardPolygons();
			ActiveRecording->PolygonCompletions.Reset();
		}

		ActiveRecording->bTilesRecording = bTilesRecording;
	}

	void StopNavigationDirtyDebugRecording()
	{
		ActiveRecording.Reset();
	}

	void RequestNavigationDirtyDebugResend(bool bNewRecording)
	{
		if (!ensureMsgf(IsInGameThread(), TEXT("Recording baselines require the game thread.")))
		{
			return;
		}

		if (bNewRecording)
		{
			BeginNavigationDirtyDebugRecordingGeneration();
			RefreshRecordingGeneration();
		}

		GResendGeneration.fetch_add(1, std::memory_order_relaxed);
	}

	static void ConfigureBacklog()
	{
		const double Seconds = FMath::Clamp(static_cast<double>(GBacklogSeconds), 0., 60.);
		const int32 Capacity = static_cast<int32>(FMath::Clamp<int64>(
			FMath::CeilToInt64(Seconds * FMath::Max(1, GRecordsPerFrame) * 60.), 64, 65536));
		// Text bursts need copied storage independently of the polygon bandwidth allowance.
		ActiveRecording->Backlog.SetLimits(Seconds, Capacity, FNavigationDebugRecordQueue::MaximumBytes);
	}

	FName GetHistogramMetricName(ENavigationHistogramMetric Metric)
	{
		switch (Metric)
		{
			case ENavigationHistogramMetric::DroppedRecords:
				return FName("DroppedRecords");
			default:
				return NAME_None;
		}
	}

	FString QuoteNavMeshDirtyDebugString(const FString& Value)
	{
		FString Escaped = Value;
		Escaped.ReplaceInline(TEXT("\\"), TEXT("\\\\"));
		Escaped.ReplaceInline(TEXT("\""), TEXT("\\\""));
		Escaped.ReplaceInline(TEXT("\n"), TEXT(" "));
		Escaped.ReplaceInline(TEXT("\r"), TEXT(" "));

		return FString::Printf(TEXT("\"%s\""), *Escaped);
	}

	static FString BoundsFields(const FBox& Bounds)
	{
		const FVector Min = Bounds.IsValid ? Bounds.Min : FVector::ZeroVector;
		const FVector Max = Bounds.IsValid ? Bounds.Max : FVector::ZeroVector;

		return FString::Printf(
			TEXT("min_x=%.3f min_y=%.3f min_z=%.3f max_x=%.3f max_y=%.3f max_z=%.3f"),
			Min.X, Min.Y, Min.Z, Max.X, Max.Y, Max.Z);
	}

	static double GetWorldEventTime(const ANavigationData& NavData)
	{
#if OBJECT_TRACE_ENABLED
		return FObjectTrace::GetObjectWorldElapsedTime(&NavData);
#else
		const UWorld* const World = NavData.GetWorld();

		return World ? World->GetTimeSeconds() : 0.;
#endif
	}

	static bool CanRecord()
	{
		RefreshRecordingGeneration();

		return ActiveRecording && IsEventRecordingRequested();
	}

	static bool EnqueueBacklogRecord(FNavigationDebugRecord&& Record, double Now)
	{
		TArray<FNavigationDebugRecord> EvictedPolygons;
		const bool bEnqueued = ActiveRecording->Backlog.Enqueue(MoveTemp(Record), Now, &EvictedPolygons);
		for (FNavigationDebugRecord& Evicted : EvictedPolygons)
		{
			if (const ANavigationData* const EvictedOwner = Evicted.Owner.Get())
			{
				ActiveRecording->ExpiredPolygons.Emplace(EvictedOwner, MoveTemp(Evicted.Polygon));
			}
		}

		return bEnqueued;
	}

	static bool QueueText(const ANavigationData& NavData, FString Text,
		ELogVerbosity::Type Verbosity, double TimeStamp)
	{
		if (!CanRecord() || (Verbosity >= ELogVerbosity::Verbose && GVerbose == 0))
		{
			return false;
		}

		ConfigureBacklog();
		FNavigationDebugRecord Record;
		Record.Owner = &NavData;
		Record.TimeStamp = TimeStamp;
		Record.Text = MoveTemp(Text);
		if (EnqueueBacklogRecord(MoveTemp(Record), FPlatformTime::Seconds()))
		{
			return true;
		}

		ActiveRecording->ResendOwners.Add(&NavData);

		return false;
	}

	bool QueueNavMeshDirtyDebugText(const ANavigationData& NavData, FString Text, ELogVerbosity::Type Verbosity)
	{
		return QueueText(NavData, MoveTemp(Text), Verbosity, GetWorldEventTime(NavData));
	}

	/** Returns false when the channel rejected the event. */
	static void WriteEventRecord(const ANavigationData& Owner, const FNavigationDebugRecord& Record)
	{
		check(IsInGameThread());
#if (UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED) && OBJECT_TRACE_ENABLED
		TRACE_OBJECT(&Owner);
		const uint64 NavDataId = FObjectTrace::GetObjectId(&Owner);
		if (Record.Kind == ENavigationDebugRecordKind::Histogram)
		{
			UE_TRACE_MINIMAL_LOG(NavigationTiles, Metrics, NavigationEventsChannel)
				<< Metrics.RecordingTime(Record.TimeStamp)
				<< Metrics.NavDataId(NavDataId)
				<< Metrics.PayloadVersion(NavigationEventsPayloadVersion)
				<< Metrics.Values(Record.Histogram.GetData(), HistogramMetricCount);
		}
		else
		{
			UE_TRACE_MINIMAL_LOG(NavigationTiles, Row, NavigationEventsChannel)
				<< Row.RecordingTime(Record.TimeStamp)
				<< Row.NavDataId(NavDataId)
				<< Row.PayloadVersion(NavigationEventsPayloadVersion)
				<< Row.Text(*Record.Text, Record.Text.Len());
		}
#endif
	}

	static void Flush(double Now)
	{
#if UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED
		check(IsInGameThread());
		if (ActiveRecording->BudgetFrame != GFrameCounter)
		{
			ActiveRecording->BudgetFrame = GFrameCounter;
			ActiveRecording->FrameRecords = 0;
		}

		const double Rate = FMath::Max(1, GetNavigationTileDebugBytesPerSecond());
		const FNavigationDebugRecord* Head = ActiveRecording->Backlog.Peek();
		const double Burst = Head && Head->Kind == ENavigationDebugRecordKind::Polygon ?
			FMath::Max(Rate, static_cast<double>(Head->Polygon.GetSizeBytes())) : Rate;
		const double Elapsed = ActiveRecording->LastBudgetTime > 0. ? FMath::Max(0., Now - ActiveRecording->LastBudgetTime) : 1.;
		ActiveRecording->ByteTokens = FMath::Min(Burst, ActiveRecording->ByteTokens + Elapsed * Rate);
		ActiveRecording->LastBudgetTime = Now;
		while (ActiveRecording->FrameRecords < FMath::Max(1, GRecordsPerFrame)
			&& (Head = ActiveRecording->Backlog.Peek()))
		{
			const bool bExpired = ActiveRecording->Backlog.IsHeadExpired(Now);
			const ANavigationData* const Owner = Head->Owner.Get();
			const bool bPolygon = Head->Kind == ENavigationDebugRecordKind::Polygon;
			const bool bThrottledSnapshot = bPolygon && Head->Polygon.Kind == ENavigationTileDebugRecordKind::TileSnapshot;
			const uint64 Bytes = bPolygon ? Head->Polygon.GetSizeBytes() : 0;
			const bool bNeedsLargerBurst = Bytes > Rate * FMath::Clamp(static_cast<double>(GBacklogSeconds), 0., FNavigationDebugRecordQueue::MaximumAge);
			if (!bExpired && Owner && bThrottledSnapshot && IsNavigationTileDebugEnabled()
				&& ActiveRecording->ByteTokens < Bytes
				&& !(bNeedsLargerBurst && ActiveRecording->ByteTokens >= 0.))
			{
				break;
			}

			FNavigationDebugRecord Record;
			ActiveRecording->Backlog.Dequeue(Record);
			++ActiveRecording->FrameRecords;
			if (bExpired)
			{
				ActiveRecording->Backlog.RecordOverflow(Owner, 1);
				if (bPolygon)
				{
					RecordNavigationQueuePolygonDroppedAge();
					if (Owner)
					{
						ActiveRecording->ExpiredPolygons.Emplace(Owner, MoveTemp(Record.Polygon));
					}
				}
				else if (Owner && Record.Kind == ENavigationDebugRecordKind::Text)
				{
					ActiveRecording->ResendOwners.Add(Owner);
				}

				continue;
			}

			if (!Owner)
			{
				ActiveRecording->Backlog.RecordOverflow(nullptr, 1);
				if (bPolygon)
				{
					RecordNavigationQueuePolygonDroppedOverflow();
				}

				continue;
			}

			if (bPolygon)
			{
#if WITH_RECAST
				const ARecastNavMesh* const NavMesh = Cast<ARecastNavMesh>(Owner);
				if (NavMesh && IsNavigationTileDebugEnabled())
				{
					WriteNavigationTileDebugRecord(*NavMesh, Record.Polygon);
					if (bThrottledSnapshot)
					{
						ActiveRecording->ByteTokens -= Bytes;
					}
					else if (ActiveRecording->ByteTokens > 0.)
					{
						// Non-snapshot control records bypass throttling so they never stall behind snapshot debt,
						// and debit only available tokens so a burst cannot starve or expire later snapshots.
						ActiveRecording->ByteTokens = FMath::Max(0., ActiveRecording->ByteTokens - Bytes);
					}
				}
#endif
			}
			else
			{
				WriteEventRecord(*Owner, Record);
			}

		}


#endif
	}

	void RecordNavMeshDirtyDebugEvent(
		const ARecastNavMesh& NavMesh, const FNavMeshDirtyDebugBox& Event, bool bBaseline)
	{
#if WITH_RECAST
		RefreshRecordingGeneration();
		const bool bDirtyArea = Event.Kind == ENavMeshDirtyDebugBoxKind::DirtyArea;
		// Polygon collection reads tile completions even when no state rows are written.
		if (!ActiveRecording || (!CanRecord() && (bDirtyArea || !IsNavigationTileDebugEnabled())))
		{
			return;
		}

		const double TimeStamp = !bBaseline && Event.WorldTimeStamp >= 0. ?
			Event.WorldTimeStamp : GetWorldEventTime(NavMesh);
		if (bDirtyArea)
		{
			FRecordingState::FInitialDirtyAreas& Initial = ActiveRecording->InitialDirtyAreas.FindOrAdd(&NavMesh);
			if (!Initial.bBaselineComplete)
			{
				if (bBaseline && Event.Sequence != 0 && Initial.LiveSequences.Contains(Event.Sequence))
				{
					return;
				}
				if (!bBaseline)
				{
					Initial.LiveSequences.Add(Event.Sequence);
				}
			}

			TStringBuilder<512> MarkedTiles;
			for (const FIntPoint& Tile : Event.MarkedTiles)
			{
				MarkedTiles.Appendf(TEXT("%s%d:%d"), MarkedTiles.Len() > 0 ? TEXT(",") : TEXT(""), Tile.X, Tile.Y);
			}

			QueueText(NavMesh, FString::Printf(
				TEXT("Dirty: sequence=%llu source=%s source_path=%s flags=%d tile_marks=%u spawned=%d marked_tiles=%s %s"),
				Event.Sequence,
				*QuoteNavMeshDirtyDebugString(Event.SourceName),
				*QuoteNavMeshDirtyDebugString(Event.SourcePath), Event.Flags,
				Event.TileMarks, Event.bSpawnedAtRuntime, *QuoteNavMeshDirtyDebugString(FString(MarkedTiles)),
				*BoundsFields(Event.Bounds)),
				ELogVerbosity::Log, TimeStamp);
			if (bBaseline && !Event.RecordingMarkedTiles.IsEmpty())
			{
				RecordNavMeshDirtyMarkedTiles(NavMesh, Event, Event.RecordingMarkedTiles, true);
			}

			return;
		}

		const bool bRebuilt = Event.Kind == ENavMeshDirtyDebugBoxKind::RebuiltTile;
		const bool bQueued = Event.Kind == ENavMeshDirtyDebugBoxKind::QueuedTile;
		FPendingTile& Pending = FindPendingTile(NavMesh, Event.Tile);
		// A Queued row stamped with a pending rebuild's time tells the reader the same frame queued the tile again, which
		// takes back that rebuild's credit for an earlier request; only a Queued row from that same frame replaces it.
		TArray<double, TInlineAllocator<2>> RebuiltTimes;
		if (!bRebuilt)
		{
			for (FPendingTileRow& Row : Pending.Rows)
			{
				if (!Row.bRemoval && Row.Event.Kind == ENavMeshDirtyDebugBoxKind::RebuiltTile)
				{
					RebuiltTimes.AddUnique(Row.TimeStamp);
					// The trace queue can expire the Queued record alone, so the Rebuilt row carries the requeue itself.
					Row.bRequeued |= bQueued && !bBaseline && !Row.bBaseline && Row.TimeStamp == TimeStamp;
				}
			}
		}
		Pending.Rows.RemoveAll([bRebuilt, bBaseline, bQueued, TimeStamp, &RebuiltTimes](const FPendingTileRow& Row)
		{
			const bool bRequeueAfterRebuild = Row.Event.Kind == ENavMeshDirtyDebugBoxKind::QueuedTile
				&& RebuiltTimes.Contains(Row.TimeStamp) && !(bQueued && Row.TimeStamp == TimeStamp);
			return !Row.bRemoval && (!bBaseline || Row.bBaseline) && !bRequeueAfterRebuild
				&& (bRebuilt || Row.Event.Kind != ENavMeshDirtyDebugBoxKind::RebuiltTile);
		});
		FPendingTileRow& Row = Pending.Rows.AddDefaulted_GetRef();
		Row.Event = Event;
		Row.TimeStamp = TimeStamp;
		Row.Cycle = FPlatformTime::Cycles64();
		Row.bBaseline = bBaseline;
		if (bRebuilt && ActiveRecording->bTilesRecording)
		{
			FNavMeshDirtyDebugBox& Completion =
				ActiveRecording->PolygonCompletions.FindOrAdd(&NavMesh).FindOrAdd(Event.Tile);
			Completion.Kind = ENavMeshDirtyDebugBoxKind::RebuiltTile;
			Completion.Tile = Event.Tile;
			Completion.Sequence = Event.Sequence;
			Completion.Time = TimeStamp;
		}
#endif
	}

	void RecordNavMeshDirtyMarkedTiles(const ARecastNavMesh& NavMesh,
		const FNavMeshDirtyDebugBox& Event, TConstArrayView<FIntPoint> MarkedTiles, bool bBaseline)
	{
#if WITH_RECAST
		if (!CanRecord())
		{
			return;
		}

		const double TimeStamp = !bBaseline && Event.WorldTimeStamp >= 0. ?
			Event.WorldTimeStamp : GetWorldEventTime(NavMesh);
		for (int32 FirstTile = Event.MarkedTiles.Num(); FirstTile < MarkedTiles.Num();
			FirstTile += FNavMeshDirtyStats::MaxMarkedTilesPerEvent)
		{
			TStringBuilder<512> Columns;
			const int32 LastTile = FMath::Min(MarkedTiles.Num(),
				FirstTile + FNavMeshDirtyStats::MaxMarkedTilesPerEvent);
			for (int32 TileIndex = FirstTile; TileIndex < LastTile; ++TileIndex)
			{
				const FIntPoint& Tile = MarkedTiles[TileIndex];
				Columns.Appendf(TEXT("%s%d:%d"), Columns.Len() > 0 ? TEXT(",") : TEXT(""), Tile.X, Tile.Y);
			}

			QueueText(NavMesh, FString::Printf(
				TEXT("DirtyMarks: sequence=%llu tile_marks=%u marked_tiles=%s"), Event.Sequence,
				Event.TileMarks, *QuoteNavMeshDirtyDebugString(FString(Columns))), ELogVerbosity::Log, TimeStamp);
		}
#endif
	}

	void RecordNavMeshDirtyDebugTileRemoval(const ARecastNavMesh& NavMesh, const FIntPoint& Tile, int32 Layer)
	{
		if (!CanRecord())
		{
			return;
		}

		FPendingTile& Pending = FindPendingTile(NavMesh, Tile);
		Pending.Rows.RemoveAll([Layer](const FPendingTileRow& Row)
		{
			return Row.bRemoval && Row.RemovedLayer == Layer;
		});
		FPendingTileRow& Row = Pending.Rows.AddDefaulted_GetRef();
		Row.TimeStamp = GetWorldEventTime(NavMesh);
		Row.Cycle = FPlatformTime::Cycles64();
		Row.RemovedLayer = Layer;
		Row.bRemoval = true;
	}

	/** Copies one tile's rows in event order for an immediate write; state rows read the tile's current layers. */
	static void AppendPendingTileRecords(const ARecastNavMesh& NavMesh, const FIntPoint& Tile,
		const FPendingTile& Pending, TArray<FNavigationDebugRecord>& OutRecords)
	{
#if WITH_RECAST
		const auto AddRow = [&OutRecords](const FPendingTileRow& Row, FString Text)
		{
			FNavigationDebugRecord& Record = OutRecords.AddDefaulted_GetRef();
			Record.TimeStamp = Row.TimeStamp;
			Record.Text = MoveTemp(Text);
		};
		bool bRemovedPlaceholder = false;
		for (const FPendingTileRow& Row : Pending.Rows)
		{
			if (Row.bRemoval)
			{
				AddRow(Row, FString::Printf(
					TEXT("Tiles: x=%d y=%d layer=%d state=Removed baseline=0 z_known=0 %s build_ms=-1.000 wait_ms=-1.000"),
					Tile.X, Tile.Y, Row.RemovedLayer, *BoundsFields(FBox(ForceInit))));

				continue;
			}

			const FNavMeshDirtyDebugBox& Event = Row.Event;
			TArray<FNavTileRef> TileRefs;
			NavMesh.GetNavMeshTilesAt(Tile.X, Tile.Y, TileRefs);
			// The debugger completes dirty requests only from Rebuilt rows, so a build whose layers a later removal
			// deleted still writes one, followed by a layerless removal at the last removal that emptied the column.
			const FPendingTileRow* RemovalAfterBuild = nullptr;
			if (TileRefs.IsEmpty() && Event.Kind == ENavMeshDirtyDebugBoxKind::RebuiltTile)
			{
				for (const FPendingTileRow& Later : Pending.Rows)
				{
					if (Later.bRemoval && Later.Cycle >= Row.Cycle)
					{
						RemovalAfterBuild = &Later;
					}
				}
			}

			if (!TileRefs.IsEmpty() && !bRemovedPlaceholder)
			{
				// Any concrete state supersedes the layerless placeholder, including a baseline or a new build.
				AddRow(Row, FString::Printf(
					TEXT("Tiles: x=%d y=%d layer=-1 state=Removed baseline=%d z_known=0 %s build_ms=-1.000 wait_ms=-1.000"),
					Tile.X, Tile.Y, Row.bBaseline, *BoundsFields(FBox(ForceInit))));
				bRemovedPlaceholder = true;
			}

			const TCHAR* const State = Event.Kind == ENavMeshDirtyDebugBoxKind::QueuedTile ?
				TEXT("Queued") : Event.Kind == ENavMeshDirtyDebugBoxKind::RunningTile ?
				TEXT("Running") : Event.Kind == ENavMeshDirtyDebugBoxKind::IdleTile ? TEXT("Idle") : TEXT("Rebuilt");
			const auto AddTile = [&NavMesh, &Tile, &Row, &Event, &AddRow, State](FNavTileRef TileRef)
			{
				int32 X = Tile.X;
				int32 Y = Tile.Y;
				int32 Layer = INDEX_NONE;
				FBox Fitted(ForceInit);
				if (TileRef.IsValid())
				{
					NavMesh.GetNavMeshTileXY(TileRef, X, Y, Layer);
					TArray<FNavPoly> Polygons;
					NavMesh.GetPolysInTile(TileRef, Polygons);
					TArray<FVector> Vertices;
					for (const FNavPoly& Polygon : Polygons)
					{
						Vertices.Reset();
						NavMesh.GetPolyVerts(Polygon.Ref, Vertices);
						for (const FVector& Vertex : Vertices)
						{
							Fitted += Vertex;
						}
					}
				}

				if (!Fitted.IsValid && Event.bHasFittedBounds)
				{
					Fitted = Event.Bounds;
				}

				if (Fitted.IsValid && Event.Bounds.IsValid)
				{
					Fitted.Min.X = Event.Bounds.Min.X;
					Fitted.Min.Y = Event.Bounds.Min.Y;
					Fitted.Max.X = Event.Bounds.Max.X;
					Fitted.Max.Y = Event.Bounds.Max.Y;
				}

				FBox RowBounds = Fitted;
				if (!Fitted.IsValid)
				{
					RowBounds = Event.Bounds;
					RowBounds.Min.Z = 0.;
					RowBounds.Max.Z = 0.;
				}

				AddRow(Row, FString::Printf(
					TEXT("Tiles: x=%d y=%d layer=%d state=%s baseline=%d z_known=%d %s build_ms=%.3f wait_ms=%.3f invoker=%d cancelled=%d%s"),
					X, Y, Layer, State, Row.bBaseline, Fitted.IsValid != 0, *BoundsFields(RowBounds),
					Event.BuildMilliseconds, Event.WaitMilliseconds, Event.bQueuedByInvoker, Event.bRunningBuildCancelled,
					Event.Kind != ENavMeshDirtyDebugBoxKind::RebuiltTile ? TEXT("") : Row.bRequeued ? TEXT(" requeued=1") : TEXT(" requeued=0")));
			};
			if (TileRefs.IsEmpty())
			{
				AddTile(FNavTileRef());
			}
			else
			{
				for (FNavTileRef TileRef : TileRefs)
				{
					AddTile(TileRef);
				}
			}

			if (RemovalAfterBuild)
			{
				// Stamped at the removal, so the column reads as rebuilt until the removal deleted it.
				AddRow(*RemovalAfterBuild, FString::Printf(
					TEXT("Tiles: x=%d y=%d layer=-1 state=Removed baseline=0 z_known=0 %s build_ms=-1.000 wait_ms=-1.000"),
					Tile.X, Tile.Y, *BoundsFields(FBox(ForceInit))));
			}
		}
#endif
	}

	static void GatherTileGridInfo(const ANavigationData& NavData, FNavMeshDirtyDebugInfo& Info)
	{
		Info.bHasRecastGrid = false;
		for (double& Origin : Info.RecastOrigin)
		{
			Origin = 0.;
		}

#if WITH_RECAST
		const ARecastNavMesh* const NavMesh = Cast<ARecastNavMesh>(&NavData);
		if (!NavMesh)
		{
			return;
		}

		Info.TileSize = static_cast<double>(NavMesh->GetTileSizeUU());
		const dtNavMesh* const Mesh = NavMesh->GetRecastMesh();
		const dtNavMeshParams* const Params = Mesh ? Mesh->getParams() : nullptr;
		if (!Params)
		{
			return;
		}

		const double Width = static_cast<double>(Params->tileWidth);
		const double Height = static_cast<double>(Params->tileHeight);
		const double OriginX = static_cast<double>(Params->orig[0]);
		const double OriginY = static_cast<double>(Params->orig[1]);
		const double OriginZ = static_cast<double>(Params->orig[2]);
		if (!FMath::IsFinite(Width) || !FMath::IsFinite(Height) || Width <= 0.
			|| Width != Height || !FMath::IsFinite(OriginX)
			|| !FMath::IsFinite(OriginY) || !FMath::IsFinite(OriginZ))
		{
			return;
		}

		Info.TileSize = Width;
		Info.RecastOrigin[0] = OriginX;
		Info.RecastOrigin[1] = OriginY;
		Info.RecastOrigin[2] = OriginZ;
		Info.bHasRecastGrid = true;
#endif
	}

	FNavMeshDirtyDebugInfo GatherNavMeshDirtyDebugInfo(
		const ANavigationData& NavData, const UNavigationSystemV1* NavSys)
	{
		FNavMeshDirtyDebugInfo Info;
		const FNavDataConfig& Config = NavData.GetConfig();
		Info.ActorName = NavData.GetName();
		Info.ClassName = NavData.GetClass()->GetName();
		Info.AgentName = Config.Name.ToString();
		Info.AgentRadius = Config.AgentRadius;
		Info.AgentHeight = Config.AgentHeight;
		Info.AgentStepHeight = Config.AgentStepHeight;
		Info.Bounds = NavData.GetBounds();
		Info.bRuntimeGeneration = NavData.SupportsRuntimeGeneration();
		GatherTileGridInfo(NavData, Info);
		switch (NavData.GetRuntimeGenerationMode())
		{
			case ERuntimeGenerationType::Static:
				Info.GenerationMode = TEXT("static");
				break;
			case ERuntimeGenerationType::DynamicModifiersOnly:
				Info.GenerationMode = TEXT("dynamic modifiers only");
				break;
			case ERuntimeGenerationType::Dynamic:
				Info.GenerationMode = TEXT("dynamic");
				break;
			default:
				Info.GenerationMode = TEXT("project default");
				break;
		}

		if (NavSys)
		{
			Info.bDefault = NavSys->GetDefaultNavDataInstance() == &NavData;
			Info.bInvokerGeneration = NavSys->IsActiveTilesGenerationEnabled();
			Info.bBuildingLocked = NavSys->IsNavigationBuildingLocked();
			Info.SupportedAgentIndex = NavSys->GetSupportedAgentIndex(&NavData);
		}

#if WITH_RECAST
		if (const ARecastNavMesh* const NavMesh = Cast<ARecastNavMesh>(&NavData))
		{
			Info.CellSize = NavMesh->GetCellSize(ENavigationDataResolution::Default);
			Info.CellHeight = NavMesh->GetCellHeight(ENavigationDataResolution::Default);
			Info.AgentStepHeight = NavMesh->GetAgentMaxStepHeight(ENavigationDataResolution::Default);
			FNavMeshMemoryStats Memory;
			if (NavMesh->GetMemoryStats(Memory))
			{
				Info.ActiveTiles = Memory.TileCount;
				Info.MaxTiles = Memory.MaxTileCount;
				Info.MemoryBytes = Memory.PoolBytes + Memory.TileDataBytes;
			}
		}
#endif

		return Info;
	}


	static FString GatherSupportedAreas(const ANavigationData& NavData)
	{
		TArray<FSupportedAreaData> SupportedAreas;
		NavData.GetSupportedAreas(SupportedAreas);
		FString Areas;
		for (const FSupportedAreaData& Area : SupportedAreas)
		{
			if (Area.AreaClass && Area.AreaID != INDEX_NONE)
			{
				if (!Areas.IsEmpty())
				{
					Areas += TEXT(",");
				}

				const UNavArea* const AreaDefaults = Cast<UNavArea>(Area.AreaClass->GetDefaultObject());
				const uint32 AgentBits = AreaDefaults ?
					AreaDefaults->SupportedAgents.PackedBits & FNavAgentSelector::AllAgentsMask : FNavAgentSelector::AllAgentsMask;
				Areas += FString::Printf(TEXT("%d:%s:%u"), Area.AreaID, *Area.AreaClass->GetPathName(), AgentBits);
			}
		}

		return Areas;
	}

	static FString GatherSettings()
	{
		const FNavigationPathTileSettings PathTileSettings = GetNavigationPathTileSettings();
		FString Settings = FString::Printf(
			TEXT("ai.debug.nav.Recording.MetricsRate=%.3f ai.debug.nav.Recording.BacklogSeconds=%.3f ai.debug.nav.Recording.RecordsPerFrame=%d ai.debug.nav.Recording.Verbose=%d ai.debug.nav.Recording.Baseline=%d ai.debug.nav.Tiles.WindowTiles=%d ai.debug.nav.Tiles.BytesPerSecond=%d ai.debug.nav.Tiles.HashDedupe=%d ai.debug.nav.Tiles.PathTiles=%d ai.debug.nav.Tiles.PathTilesPerSecond=%d ai.debug.nav.Tiles.PathTileBudgetPercent=%d ai.debug.nav.Tiles.PathTilePinSeconds=%.3f"),
			GMetricsRate, GBacklogSeconds, GRecordsPerFrame, GVerbose, GBaseline,
			GetNavigationTileDebugWindow(), GetNavigationTileDebugBytesPerSecond(),
			GetNavigationTileDebugDedupe(), PathTileSettings.bEnabled,
			PathTileSettings.TilesPerSecond, PathTileSettings.BudgetPercent, PathTileSettings.PinSeconds);
		IConsoleVariable* const RedDuration = IConsoleManager::Get().FindConsoleVariable(
			TEXT("ai.nav.RecentlyBuildTileDisplayTime"));
		if (RedDuration)
		{
			Settings += FString::Printf(TEXT(" ai.nav.RecentlyBuildTileDisplayTime=%.3f"), GetNavMeshDirtyDebugRecentTileDuration());
		}

		Settings += FString::Printf(
			TEXT(" ai.debug.nav.DirtyIssues.ActiveBuckets60Seconds=%d ai.debug.nav.DirtyIssues.QueueGrowingBuckets=%d ai.debug.nav.DirtyIssues.WaitMilliseconds=%.3f ai.debug.nav.DirtyIssues.TileMarks=%d"),
			GDirtyIssueActiveBuckets60Seconds, GDirtyIssueQueueGrowingBuckets,
			GDirtyIssueWaitMilliseconds, GDirtyIssueTileMarks);
		Settings += FString::Printf(TEXT(" slow_tile_build_ms=%.3f"), GSlowTileBuildMilliseconds);

		return Settings;
	}

	struct FDirtyIssueRuleDefinition
	{
		const TCHAR* Name;
		const TCHAR* Fix;
	};

	static FDirtyIssueRuleDefinition GetDirtyIssueRuleDefinition(ENavMeshDirtyIssueKind Kind)
	{
		switch (Kind)
		{
			case ENavMeshDirtyIssueKind::PersistentSource:
				return {TEXT("PersistentSource"), TEXT("If this source does not need to block navigation, turn off Can Ever Affect Navigation on it, or use a nav modifier instead.")};
			case ENavMeshDirtyIssueKind::GrowingQueue:
				return {TEXT("GrowingQueue"), TEXT("")};
			case ENavMeshDirtyIssueKind::SlowTile:
				return {TEXT("SlowTile"), TEXT("Simplify collision around this tile or reduce the number of tiles waiting to rebuild.")};
			case ENavMeshDirtyIssueKind::LargeDirtyArea:
				return {TEXT("LargeDirtyArea"), TEXT("")};
			default:
				return {TEXT("Unknown"), TEXT("")};
		}
	}

	static FString MakeAsciiLabel(const FString& Name)
	{
		FString Label = Name;
		for (TCHAR& Character : Label)
		{
			if (Character < 32 || Character > 126)
			{
				Character = '?';
			}
		}

		return Label.IsEmpty() ? FString(TEXT("Unknown source")) : Label;
	}

	static FString MakeDirtyIssueText(uint32 Id, bool bActive, const FNavMeshDirtyIssue& Issue)
	{
		FString Text = FString::Printf(TEXT("Issue: id=%u active=%d rule=%s message=%s fix=%s %s"),
			Id, bActive, *Issue.Rule, *QuoteNavMeshDirtyDebugString(Issue.Message),
			*QuoteNavMeshDirtyDebugString(Issue.Fix), *BoundsFields(Issue.Bounds));
		if (!Issue.SourceName.IsEmpty() || !Issue.SourcePath.IsEmpty())
		{
			Text += FString::Printf(TEXT(" source=%s source_path=%s spawned=%d"),
				*QuoteNavMeshDirtyDebugString(Issue.SourceName), *QuoteNavMeshDirtyDebugString(Issue.SourcePath), Issue.bSpawnedAtRuntime ? 1 : 0);
		}
		if (Issue.bHasTile)
		{
			Text += FString::Printf(TEXT(" tile_x=%d tile_y=%d"), Issue.Tile.X, Issue.Tile.Y);
		}

		return Text;
	}

	static void RecordDirtyIssues(const ANavigationData& NavData, const FNavMeshDirtyDebugSnapshot& Snapshot,
		TMap<uint32, FNavMeshDirtyIssue>& Previous)
	{
		FNavMeshDirtyIssueThresholds Thresholds;
		Thresholds.ActiveBuckets60Seconds = GDirtyIssueActiveBuckets60Seconds;
		Thresholds.QueueGrowingBuckets = GDirtyIssueQueueGrowingBuckets;
		Thresholds.WaitMilliseconds = GDirtyIssueWaitMilliseconds;
		Thresholds.TileMarks = GDirtyIssueTileMarks;
		TArray<FNavMeshDirtyIssue> Issues;
		EvaluateDirtyIssues(Snapshot, Issues, Thresholds);
		UpdateDirtyIssueRecords(Issues, Previous,
			[&NavData](uint32 Id, bool bActive, const FNavMeshDirtyIssue& Issue)
			{
				return QueueNavMeshDirtyDebugText(NavData, MakeDirtyIssueText(Id, bActive, Issue));
			});
	}

	struct FDirtyIssueIdentity
	{
		ENavMeshDirtyIssueKind Kind;
		uint32 SourceId = 0;
		FString Source;
		FIntPoint Tile = FIntPoint::ZeroValue;

		explicit FDirtyIssueIdentity(const FNavMeshDirtyIssue& Issue)
			: Kind(Issue.Kind)
		{
			switch (Kind)
			{
				case ENavMeshDirtyIssueKind::PersistentSource:
					SourceId = Issue.SourceId;
					break;
				case ENavMeshDirtyIssueKind::LargeDirtyArea:
					Source = Issue.SourcePath.IsEmpty() ? Issue.SourceName : Issue.SourcePath;
					break;
				case ENavMeshDirtyIssueKind::SlowTile:
					Tile = Issue.Tile;
					break;
				case ENavMeshDirtyIssueKind::GrowingQueue:
					break;
			}
		}

		bool operator==(const FDirtyIssueIdentity& Other) const
		{
			return Kind == Other.Kind && SourceId == Other.SourceId
				&& Source == Other.Source && Tile == Other.Tile;
		}

		friend uint32 GetTypeHash(const FDirtyIssueIdentity& Identity)
		{
			return HashCombineFast(GetTypeHash(static_cast<uint8>(Identity.Kind)),
				HashCombineFast(GetTypeHash(Identity.SourceId),
					HashCombineFast(GetTypeHash(Identity.Source), GetTypeHash(Identity.Tile))));
		}
	};

	static std::atomic<uint32> GNextDirtyIssueId{1};

	void UpdateDirtyIssueRecords(const TArray<FNavMeshDirtyIssue>& Issues,
		TMap<uint32, FNavMeshDirtyIssue>& Previous,
		TFunctionRef<bool(uint32, bool, const FNavMeshDirtyIssue&)> Record)
	{
		TMap<uint32, FNavMeshDirtyIssue> Current;
		TMap<FDirtyIssueIdentity, uint32> PreviousIds;
		TSet<FDirtyIssueIdentity> CurrentIdentities;
		for (const TPair<uint32, FNavMeshDirtyIssue>& Issue : Previous)
		{
			PreviousIds.Add(FDirtyIssueIdentity(Issue.Value), Issue.Key);
		}

		for (const FNavMeshDirtyIssue& Issue : Issues)
		{
			const FDirtyIssueIdentity Identity(Issue);
			if (CurrentIdentities.Contains(Identity))
			{
				continue;
			}
			CurrentIdentities.Add(Identity);
			const uint32* const PreviousId = PreviousIds.Find(Identity);
			const uint32 Id = PreviousId ? *PreviousId : GNextDirtyIssueId.fetch_add(1, std::memory_order_relaxed);

			const FNavMeshDirtyIssue* const Existing = Previous.Find(Id);
			if (!Existing || Existing->Message != Issue.Message || !Existing->Bounds.Equals(Issue.Bounds)
				|| Existing->SourceName != Issue.SourceName || Existing->SourcePath != Issue.SourcePath
				|| Existing->bSpawnedAtRuntime != Issue.bSpawnedAtRuntime)
			{
				// A rejected record keeps the last recorded state, so the next update retries it.
				if (!Record(Id, true, Issue))
				{
					if (Existing)
					{
						Current.Add(Id, *Existing);
					}
					continue;
				}
			}
			Current.Add(Id, Issue);
		}

		for (const TPair<uint32, FNavMeshDirtyIssue>& Issue : Previous)
		{
			if (!Current.Contains(Issue.Key) && !Record(Issue.Key, false, Issue.Value))
			{
				Current.Add(Issue.Key, Issue.Value);
			}
		}

		Previous = MoveTemp(Current);
	}

	void EvaluateDirtyIssues(const FNavMeshDirtyDebugSnapshot& Snapshot,
		TArray<FNavMeshDirtyIssue>& OutIssues, const FNavMeshDirtyIssueThresholds& Thresholds)
	{
		OutIssues.Reset();
		OutIssues.Reserve(MaxDirtyIssues);
		const auto AddIssue = [&OutIssues](ENavMeshDirtyIssueKind Kind, const FBox& Bounds, FString Message) -> FNavMeshDirtyIssue&
		{
			FNavMeshDirtyIssue& Issue = OutIssues.AddDefaulted_GetRef();
			Issue.Kind = Kind;
			Issue.Bounds = Bounds;
			Issue.Message = MoveTemp(Message);
			const FDirtyIssueRuleDefinition Definition = GetDirtyIssueRuleDefinition(Kind);
			Issue.Rule = Definition.Name;
			Issue.Fix = Definition.Fix;

			return Issue;
		};

		if (Snapshot.QueueGrowingBuckets >= FMath::Max(1, Thresholds.QueueGrowingBuckets))
		{
			FBox QueueBounds(ForceInit);
			for (const FNavMeshDirtyDebugBox& Box : Snapshot.Boxes)
			{
				if (Box.Bounds.IsValid && (Box.Kind == ENavMeshDirtyDebugBoxKind::QueuedTile ||
					Box.Kind == ENavMeshDirtyDebugBoxKind::RunningTile))
				{
					QueueBounds += Box.Bounds;
				}
			}

			AddIssue(ENavMeshDirtyIssueKind::GrowingQueue, QueueBounds,
				TEXT("Navmesh rebuilds are falling behind"));
		}

		for (const FNavMeshDirtyStatsSource& Source : Snapshot.Stats.Last60Seconds.Sources)
		{
			if (OutIssues.Num() >= MaxDirtyIssues)
			{
				return;
			}

			if (Source.ActiveBuckets60Seconds >= FMath::Max(1, Thresholds.ActiveBuckets60Seconds))
			{
				FNavMeshDirtyIssue& Issue = AddIssue(ENavMeshDirtyIssueKind::PersistentSource, Source.LastBounds,
					FString::Printf(TEXT("%s keeps rebuilding the navmesh (%d of 12 five-second windows)"),
						*MakeAsciiLabel(Source.Name), Source.ActiveBuckets60Seconds));
				Issue.SourceName = Source.Name;
				Issue.SourcePath = Source.SourcePath;
				Issue.bSpawnedAtRuntime = Source.bSpawnedAtRuntime;
				Issue.SourceId = Source.SourceId;
			}
		}

		TSet<FIntPoint> SlowTiles;
		TMap<TPair<FString, FString>, int32> LargeAreaIssues;
		TMap<TPair<FString, FString>, uint32> LargestTileMarks;
		for (const FNavMeshDirtyDebugBox& Box : Snapshot.Boxes)
		{
			if (Box.Kind == ENavMeshDirtyDebugBoxKind::DirtyArea)
			{
				if (Box.TileMarks > static_cast<uint32>(FMath::Max(0, Thresholds.TileMarks)))
				{
					// One issue per source: it keeps the largest tile-mark count and covers every large box.
					const TPair<FString, FString> SourceKey(Box.SourcePath, Box.SourceName);
					if (const int32* const ExistingIndex = LargeAreaIssues.Find(SourceKey))
					{
						FNavMeshDirtyIssue& Existing = OutIssues[*ExistingIndex];
						if (Box.Bounds.IsValid)
						{
							Existing.Bounds += Box.Bounds;
						}

						uint32& LargestMarks = LargestTileMarks.FindChecked(SourceKey);
						if (Box.TileMarks > LargestMarks)
						{
							LargestMarks = Box.TileMarks;
							Existing.Message = FString::Printf(TEXT("%s dirtied a large area (%u tile marks)"),
								*MakeAsciiLabel(Box.SourceName), Box.TileMarks);
						}
					}
					else if (OutIssues.Num() < MaxDirtyIssues)
					{
						LargeAreaIssues.Add(SourceKey, OutIssues.Num());
						LargestTileMarks.Add(SourceKey, Box.TileMarks);
						FNavMeshDirtyIssue& Issue = AddIssue(ENavMeshDirtyIssueKind::LargeDirtyArea, Box.Bounds,
							FString::Printf(TEXT("%s dirtied a large area (%u tile marks)"),
								*MakeAsciiLabel(Box.SourceName), Box.TileMarks));
						Issue.SourceName = Box.SourceName;
						Issue.SourcePath = Box.SourcePath;
						Issue.bSpawnedAtRuntime = Box.bSpawnedAtRuntime;
					}
				}

				continue;
			}

			if (OutIssues.Num() >= MaxDirtyIssues)
			{
				continue;
			}

			if (OutIssues.Num() >= MaxDirtyIssues)
			{
				continue;
			}

			if (Box.WaitMilliseconds >= 0. &&
				Box.WaitMilliseconds > FMath::Max(0.f, Thresholds.WaitMilliseconds) &&
				!SlowTiles.Contains(Box.Tile))
			{
				SlowTiles.Add(Box.Tile);
				FNavMeshDirtyIssue& Issue = AddIssue(ENavMeshDirtyIssueKind::SlowTile, Box.Bounds,
					FString::Printf(TEXT("Navmesh took %.1f s to update here (tile %d,%d)"),
						Box.WaitMilliseconds / 1000., Box.Tile.X, Box.Tile.Y));
				Issue.Tile = Box.Tile;
				Issue.bHasTile = true;
			}
		}
	}
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/NavigationRecordingQueueTestAccess.inl"
#endif

void FNavigationDirtyDebugRecorder::RecordTileRemoval(
	const ARecastNavMesh& NavMesh, const FIntPoint& Tile, int32 Layer)
{
#if WITH_RECAST
	using namespace UE::Navigation;
	if (!ActiveRecording || !IsNavigationTileDebugEnabled())
	{
		return;
	}

	check(IsInGameThread());
	FNavDataState* const State = States.Find(&NavMesh);
	if (!State)
	{
		return;
	}

	FNavigationDebugRecord Record;
	if (!State->Tiles.CaptureTileRemoval(Tile, Layer, Record.Polygon))
	{
		return;
	}

	Record.Owner = &NavMesh;
	Record.Kind = ENavigationDebugRecordKind::Polygon;
	Record.TimeStamp = GetWorldEventTime(NavMesh);
	Record.Polygon.TimeStamp = Record.TimeStamp;
	ConfigureBacklog();
	if (!ActiveRecording->Backlog.Enqueue(MoveTemp(Record), FPlatformTime::Seconds()))
	{
		State->Tiles.RejectRecord(Record.Polygon);
	}
#endif
}

void FNavigationDirtyDebugRecorder::RecordRemoval(const ANavigationData& NavData)
{
	if (UE::Navigation::ActiveRecording)
	{
		UE::Navigation::ActiveRecording->ResendOwners.Remove(&NavData);
		UE::Navigation::ActiveRecording->PendingTiles.Remove(&NavData);
		UE::Navigation::ActiveRecording->PolygonCompletions.Remove(&NavData);
		UE::Navigation::ActiveRecording->PendingTileOrder.Remove(&NavData);
	}

	if (!States.Contains(&NavData))
	{
		return;
	}
	check(IsInGameThread());

	if (UE::Navigation::CanRecord())
	{
		// The owner may be destroyed before the next frame, so lifetime closure cannot wait in the FIFO.
		FNavigationDebugRecord Record;
		Record.TimeStamp = UE::Navigation::GetWorldEventTime(NavData);
		Record.Text = FString::Printf(TEXT("Lifecycle: state=Removed name=%s class=%s"),
				*UE::Navigation::QuoteNavMeshDirtyDebugString(NavData.GetName()),
				*UE::Navigation::QuoteNavMeshDirtyDebugString(NavData.GetClass()->GetName()));
		UE::Navigation::WriteEventRecord(NavData, Record);
	}

#if WITH_RECAST
	const ARecastNavMesh* const NavMesh = Cast<ARecastNavMesh>(&NavData);
	FNavDataState* const State = States.Find(&NavData);
	if (NavMesh && State && UE::Navigation::IsNavigationTileDebugEnabled())
	{
		TArray<FNavigationTileDebugRecord> Records;
		State->Tiles.CloseViewerWindows(UE::Navigation::GetWorldEventTime(NavData), Records);
		for (const FNavigationTileDebugRecord& Record : Records)
		{
			UE::Navigation::WriteNavigationTileDebugRecord(*NavMesh, Record);
		}
	}
#endif

	States.Remove(&NavData);
}

void FNavigationDirtyDebugRecorder::CloseViewerWindows()
{
#if WITH_RECAST
	check(IsInGameThread());
	for (TPair<TWeakObjectPtr<const ANavigationData>, FNavDataState>& State : States)
	{
		const ARecastNavMesh* const NavMesh = Cast<ARecastNavMesh>(State.Key.Get());
		if (!NavMesh)
		{
			continue;
		}

		// Queued polygon records are discarded with the channel, so these cannot wait in the FIFO.
		TArray<FNavigationTileDebugRecord> Records;
		State.Value.Tiles.CloseViewerWindows(UE::Navigation::GetWorldEventTime(*NavMesh), Records);
		for (const FNavigationTileDebugRecord& Record : Records)
		{
			UE::Navigation::WriteNavigationTileDebugRecord(*NavMesh, Record);
		}
	}
#endif
}

bool FNavigationDirtyDebugRecorder::PollRecordingSinks()
{
	using namespace UE::Navigation;
	check(IsInGameThread());
	const bool bTilesRecording = IsNavigationTileDebugEnabled();
	if (!IsEventRecordingRequested() && !bTilesRecording)
	{
		States.Empty();
		ClearNavigationPathTileRequests();
		bWasRecording = false;
		bWasTilesRecording = false;

		return false;
	}

	if (bWasTilesRecording && !bTilesRecording)
	{
		ClearNavigationPathTileRequests();
		for (TPair<TWeakObjectPtr<const ANavigationData>, FNavDataState>& State : States)
		{
			State.Value.Tiles.Reset();
		}
	}

	bWasTilesRecording = bTilesRecording;

	return true;
}

void FNavigationDirtyDebugRecorder::Tick(UNavigationSystemV1& NavSys)
{
	using namespace UE::Navigation;
	check(IsInGameThread());
	if (!PollRecordingSinks())
	{
		StopNavigationDirtyDebugRecording();

		return;
	}

	const bool bVerboseRecording = CanRecord() && GVerbose != 0;
	const bool bVerboseResumed = bWasRecording && bVerboseRecording && !bWasVerboseRecording;
	bWasVerboseRecording = bVerboseRecording;
	StartNavigationDirtyDebugRecording();

	const bool bRecording = CanRecord();
	const bool bRecordingResumed = bRecording && !bWasRecording;
	const bool bTilesRecording = IsNavigationTileDebugEnabled();
	if (!ActiveRecording || (!bRecording && !bTilesRecording))
	{
		States.Empty();
		StopNavigationDirtyDebugRecording();

		bWasRecording = false;

		return;
	}

	// Rewind turns the trace channels off and on within one frame when a session starts, so bRecording never
	// shows the transition and the new session needs an explicit resend.
	const uint32 ResendGeneration = GResendGeneration.load(std::memory_order_relaxed);
	const bool bNewRecording = LastRecordingGeneration != ActiveRecording->Generation;
	LastRecordingGeneration = ActiveRecording->Generation;
	const bool bResendRequested = ResendGeneration != LastResendGeneration;
	LastResendGeneration = ResendGeneration;
	if (bNewRecording || bResendRequested || bVerboseResumed || bRecordingResumed)
	{
		if (!bNewRecording)
		{
			for (TPair<TWeakObjectPtr<const ANavigationData>, FNavDataState>& State : States)
			{
				TMap<uint32, FNavMeshDirtyIssue> PreviousIssues = MoveTemp(State.Value.Issues);
				FNavigationTileDebugRecorder PreviousTiles = MoveTemp(State.Value.Tiles);
				State.Value = FNavDataState();
				State.Value.Issues = MoveTemp(PreviousIssues);
				State.Value.Issues.GenerateKeyArray(State.Value.PendingIssueIds);
				State.Value.Tiles = MoveTemp(PreviousTiles);
				State.Value.Tiles.Reset(true);
			}
		}
		else
		{
			States.Empty();
		}
	}

	bWasRecording = bRecording;
	const double Now = FPlatformTime::Seconds();
	for (auto Owner = ActiveRecording->ResendOwners.CreateIterator(); Owner; ++Owner)
	{
		if (!Owner->IsValid())
		{
			Owner.RemoveCurrent();
		}
	}

	const FString Settings = GatherSettings();
	for (auto State = States.CreateIterator(); State; ++State)
	{
		if (!State.Key().IsValid())
		{
			State.RemoveCurrent();
		}
	}

	// The backlog is shared by every navigation system, so each recorder rolls back only its own world's records.
	// Without tile recording or a state, the hashes were already reset and a rollback would restore stale ones.
	ActiveRecording->ExpiredPolygons.RemoveAll([this, &NavSys, bTilesRecording](
		const TPair<TWeakObjectPtr<const ANavigationData>, FNavigationTileDebugRecord>& Expired)
	{
		const ANavigationData* const Owner = Expired.Key.Get();
		if (!Owner)
		{
			return true;
		}

		if (Owner->GetWorld() != NavSys.GetWorld())
		{
			return false;
		}

		FNavDataState* const State = bTilesRecording ? States.Find(Owner) : nullptr;
		if (State)
		{
			State->Tiles.RejectRecord(Expired.Value);
		}

		return true;
	});

	for (const ANavigationData* const NavData : NavSys.NavDataSet)
	{
		if (!NavData)
		{
			continue;
		}

		const TWeakObjectPtr<const ANavigationData> Key(NavData);
		// Recovery can join an existing FIFO when there is room for another state row.
		const bool bResend = ActiveRecording->Backlog.CanEnqueueRecords(1, sizeof(FNavigationDebugRecord) + 4096)
			&& ActiveRecording->ResendOwners.Remove(Key) > 0;
		if (bResend)
		{
			FNavDataState* const Previous = States.Find(Key);
			if (Previous)
			{
				TMap<uint32, FNavMeshDirtyIssue> PreviousIssues = MoveTemp(Previous->Issues);
				FNavigationTileDebugRecorder PreviousTiles = MoveTemp(Previous->Tiles);
				*Previous = FNavDataState();
				Previous->Issues = MoveTemp(PreviousIssues);
				Previous->Issues.GenerateKeyArray(Previous->PendingIssueIds);
				Previous->Tiles = MoveTemp(PreviousTiles);
				Previous->Tiles.Reset(true);
			}
		}

		const bool bNew = bResend || bVerboseResumed || bRecordingResumed || !States.Contains(Key);
		FNavDataState& State = States.FindOrAdd(Key);
		// Loss recovery needs current tile states even when the optional startup baseline is disabled.
		const bool bSendBaseline = bNew && bRecording && (GBaseline != 0 || bResend || bVerboseResumed);
		const uint64 DropsBeforeBaseline = ActiveRecording->Backlog.GetDroppedRecords(NavData);
		FNavMeshDirtyDebugInfo GridInfo;
		GatherTileGridInfo(*NavData, GridInfo);
		const bool bGridChanged = GridInfo.bHasRecastGrid != State.Info.bHasRecastGrid
			|| GridInfo.TileSize != State.Info.TileSize
			|| GridInfo.RecastOrigin[0] != State.Info.RecastOrigin[0]
			|| GridInfo.RecastOrigin[1] != State.Info.RecastOrigin[1]
			|| GridInfo.RecastOrigin[2] != State.Info.RecastOrigin[2];
		bool bDynamicInfoChanged = false;
		if (bNew || (bRecording && (State.Settings != Settings || Now >= State.NextSampleTime
			|| State.Info.bBuildingLocked != NavSys.IsNavigationBuildingLocked())))
		{
			FNavMeshDirtyDebugInfo SampledInfo = GatherNavMeshDirtyDebugInfo(*NavData, &NavSys);
			bDynamicInfoChanged = SampledInfo.bBuildingLocked != State.Info.bBuildingLocked
				|| SampledInfo.ActorName != State.Info.ActorName || SampledInfo.ClassName != State.Info.ClassName
				|| SampledInfo.AgentName != State.Info.AgentName || !SampledInfo.Bounds.Equals(State.Info.Bounds)
				|| SampledInfo.AgentRadius != State.Info.AgentRadius || SampledInfo.AgentHeight != State.Info.AgentHeight
				|| SampledInfo.AgentStepHeight != State.Info.AgentStepHeight
				|| SampledInfo.CellSize != State.Info.CellSize || SampledInfo.CellHeight != State.Info.CellHeight
				|| SampledInfo.SupportedAgentIndex != State.Info.SupportedAgentIndex
				|| SampledInfo.TileSize != State.Info.TileSize || SampledInfo.bHasRecastGrid != State.Info.bHasRecastGrid
				|| SampledInfo.RecastOrigin[0] != State.Info.RecastOrigin[0]
				|| SampledInfo.RecastOrigin[1] != State.Info.RecastOrigin[1]
				|| SampledInfo.RecastOrigin[2] != State.Info.RecastOrigin[2]
				|| SampledInfo.ActiveTiles != State.Info.ActiveTiles || SampledInfo.MaxTiles != State.Info.MaxTiles
				|| SampledInfo.MemoryBytes != State.Info.MemoryBytes || SampledInfo.bDefault != State.Info.bDefault
				|| SampledInfo.bInvokerGeneration != State.Info.bInvokerGeneration
				|| SampledInfo.GenerationMode != State.Info.GenerationMode
				|| SampledInfo.bRuntimeGeneration != State.Info.bRuntimeGeneration;
			const FString Areas = GatherSupportedAreas(*NavData);
			bDynamicInfoChanged |= State.Areas != Areas;
			State.Areas = Areas;
			State.Info = MoveTemp(SampledInfo);
		}
		else if (bGridChanged)
		{
			State.Info.TileSize = GridInfo.TileSize;
			State.Info.bHasRecastGrid = GridInfo.bHasRecastGrid;
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				State.Info.RecastOrigin[Axis] = GridInfo.RecastOrigin[Axis];
			}
		}

		State.bInfoPending |= bNew || State.Settings != Settings || bGridChanged || bDynamicInfoChanged;

		const FNavMeshDirtyDebugInfo& Info = State.Info;
		if (bSendBaseline)
		{
			QueueNavMeshDirtyDebugText(*NavData, FString::Printf(
				TEXT("Baseline: state=Begin history_start=%.6f"), GetNavigationInsightsHistoryStart(*NavData)));
		}

		if (bNew && bRecording)
		{
			QueueNavMeshDirtyDebugText(*NavData, FString::Printf(
				TEXT("Lifecycle: state=Present name=%s class=%s"),
				*QuoteNavMeshDirtyDebugString(Info.ActorName), *QuoteNavMeshDirtyDebugString(Info.ClassName)));
		}

		if (bRecording && State.bInfoPending)
		{
			State.Settings = Settings;
			const FColor Color = NavData->GetConfig().Color;
			const FString& Areas = State.Areas;

			FString Agents;
			const UNavigationSystemV1* const NavigationSystem = UNavigationSystemV1::GetCurrent(NavData->GetWorld());
			const int32 AgentIndex = NavigationSystem ? NavigationSystem->GetSupportedAgentIndex(NavData) : INDEX_NONE;
			if (NavigationSystem)
			{
				const TArray<FNavDataConfig>& SupportedAgents = NavigationSystem->GetSupportedAgents();
				for (int32 Index = 0; Index < SupportedAgents.Num(); ++Index)
				{
					Agents += FString::Printf(TEXT("%s%d:%s"), Agents.IsEmpty() ? TEXT("") : TEXT(","), Index,
						*SupportedAgents[Index].Name.ToString());
				}
			}

			const FString GridFields = Info.bHasRecastGrid ? FString::Printf(
				TEXT("recast_origin_x=%.17g recast_origin_y=%.17g recast_origin_z=%.17g "),
				Info.RecastOrigin[0], Info.RecastOrigin[1], Info.RecastOrigin[2]) : FString();
			State.bInfoPending = !QueueText(*NavData, FString::Printf(
				TEXT("Info: name=%s class=%s agent=%s color=%u,%u,%u,%u tile_size=%.17g %scell_size=%.3f cell_height=%.3f agent_radius=%.3f agent_height=%.3f step=%.3f mode=%s default=%d runtime=%d invoker_generation=%d locked=%d active_tiles=%d max_tiles=%d memory_bytes=%llu areas=%s agents=%s agent_index=%d %s"),
				*QuoteNavMeshDirtyDebugString(Info.ActorName), *QuoteNavMeshDirtyDebugString(Info.ClassName),
				*QuoteNavMeshDirtyDebugString(Info.AgentName), Color.R, Color.G, Color.B, Color.A,
				Info.TileSize, *GridFields, Info.CellSize, Info.CellHeight, Info.AgentRadius, Info.AgentHeight,
				Info.AgentStepHeight, *QuoteNavMeshDirtyDebugString(Info.GenerationMode),
				Info.bDefault, Info.bRuntimeGeneration, Info.bInvokerGeneration, Info.bBuildingLocked,
				Info.ActiveTiles, Info.MaxTiles, Info.MemoryBytes, *QuoteNavMeshDirtyDebugString(Areas),
				*QuoteNavMeshDirtyDebugString(Agents), AgentIndex, *Settings),
				ELogVerbosity::Log, GetWorldEventTime(*NavData));
		}

		FNavMeshDirtyDebugSnapshot Snapshot = GetNavMeshDirtyDebugSnapshot(
			*NavData, Now, bSendBaseline ? 65536 : 768);
		// The snapshot skips these on purpose to stay small; they are not dropped records.

#if WITH_RECAST
		const ARecastNavMesh* const NavMesh = Cast<ARecastNavMesh>(NavData);
		if (NavMesh)
		{
			if (bSendBaseline)
			{
				for (const FNavMeshDirtyDebugBox& Event : Snapshot.Boxes)
				{
					if (Event.Kind == ENavMeshDirtyDebugBoxKind::QueuedTile
						|| Event.Kind == ENavMeshDirtyDebugBoxKind::RunningTile
						|| Event.Kind == ENavMeshDirtyDebugBoxKind::DirtyArea)
					{
						RecordNavMeshDirtyDebugEvent(*NavMesh, Event, true);
					}
				}
			}
			FRecordingState::FInitialDirtyAreas& Initial = ActiveRecording->InitialDirtyAreas.FindOrAdd(Key);
			Initial.bBaselineComplete = bRecording;
			Initial.LiveSequences.Reset();

			TArray<FNavMeshDirtyDebugBox> Rebuilt;
			if (const TMap<FIntPoint, FNavMeshDirtyDebugBox>* const Completions =
				ActiveRecording->PolygonCompletions.Find(Key))
			{
				for (const TPair<FIntPoint, FNavMeshDirtyDebugBox>& Completion : *Completions)
				{
					Rebuilt.Add(Completion.Value);
					State.LastSequence = FMath::Max(State.LastSequence, Completion.Value.Sequence);
				}

				ActiveRecording->PolygonCompletions.Remove(Key);
			}

			TArray<FNavigationTileDebugRecord> PolygonRecordsToQueue;
			State.Tiles.Collect(*NavMesh, Rebuilt, GetWorldEventTime(*NavData), PolygonRecordsToQueue);
			for (FNavigationTileDebugRecord& Polygon : PolygonRecordsToQueue)
			{
				FNavigationDebugRecord Record;
				Record.Owner = NavData;
				Record.TimeStamp = Polygon.TimeStamp;
				Record.Kind = ENavigationDebugRecordKind::Polygon;
				Record.Polygon = MoveTemp(Polygon);
				ConfigureBacklog();
				// Path tiles fit only while a quarter of the backlog stays free, so they cannot crowd out viewer-window tiles.
				const bool bPathTileHasRoom = !Record.Polygon.bPathTile
					|| ActiveRecording->Backlog.CanEnqueueWithReserve(Record.GetSizeBytes(), 0.25);
				if (!bPathTileHasRoom || !ActiveRecording->Backlog.Enqueue(MoveTemp(Record), Now))
				{
					State.Tiles.RejectRecord(Record.Polygon);
				}
			}
		}
#endif

		TMap<uint32, FBox> BoundsNow;
		for (const FNavigationBounds& Bounds : NavSys.GetNavigationBounds())
		{
			if (Info.SupportedAgentIndex != INDEX_NONE
				&& !Bounds.SupportedAgents.Contains(Info.SupportedAgentIndex))
			{
				continue;
			}

			BoundsNow.Add(Bounds.UniqueID, Bounds.AreaBox);
			const FBox* const Previous = State.Bounds.Find(Bounds.UniqueID);
			if ((bSendBaseline || !bNew) && (!Previous || !Previous->Equals(Bounds.AreaBox)))
			{
				QueueNavMeshDirtyDebugText(*NavData, FString::Printf(
					TEXT("Bounds: id=%u state=Present %s"), Bounds.UniqueID, *BoundsFields(Bounds.AreaBox)),
					ELogVerbosity::Verbose);
			}
		}

		for (const TPair<uint32, FBox>& Previous : State.Bounds)
		{
			if (!BoundsNow.Contains(Previous.Key))
			{
				QueueNavMeshDirtyDebugText(*NavData, FString::Printf(
					TEXT("Bounds: id=%u state=Removed %s"), Previous.Key, *BoundsFields(Previous.Value)),
					ELogVerbosity::Verbose);
			}
		}

		// Bounds and invokers retain their last recorded values while QueueText suppresses verbose rows.
		if (GVerbose != 0)
		{
			State.Bounds = MoveTemp(BoundsNow);
		}

		TMap<uint32, FNavDataState::FInvokerState> InvokersNow;
		NavSys.ForEachNavigationInvoker([NavData, &Info, &State, &InvokersNow, bSendBaseline, bNew](
			const FNavigationInvoker& Invoker)
		{
			if (Info.SupportedAgentIndex != INDEX_NONE
				&& !Invoker.SupportedAgents.Contains(Info.SupportedAgentIndex))
			{
				return;
			}

			const UObject* Object = Invoker.Actor.Get();
			if (!Object)
			{
				Object = Invoker.Object.GetObject();
			}

			FVector Location;
			if (!Object || !Invoker.GetLocation(Location))
			{
				return;
			}

			const uint32 Id = Object->GetUniqueID();
			const FNavDataState::FInvokerState Current = {
				Location, Invoker.GenerationRadius, Invoker.RemovalRadius};
			InvokersNow.Add(Id, Current);
			const FNavDataState::FInvokerState* const Previous = State.Invokers.Find(Id);
			if ((bSendBaseline || !bNew) && (!Previous || Previous->Location != Current.Location
				|| Previous->GenerationRadius != Current.GenerationRadius
				|| Previous->RemovalRadius != Current.RemovalRadius))
			{
				QueueNavMeshDirtyDebugText(*NavData, FString::Printf(
					TEXT("Invokers: id=%u state=Present x=%.3f y=%.3f z=%.3f generation_radius=%.3f removal_radius=%.3f"),
					Id, Location.X, Location.Y, Location.Z, Invoker.GenerationRadius, Invoker.RemovalRadius),
					ELogVerbosity::Verbose);
			}
		});
		for (const TPair<uint32, FNavDataState::FInvokerState>& Previous : State.Invokers)
		{
			if (!InvokersNow.Contains(Previous.Key))
			{
				QueueNavMeshDirtyDebugText(*NavData, FString::Printf(
					TEXT("Invokers: id=%u state=Removed"), Previous.Key), ELogVerbosity::Verbose);
			}
		}

		if (GVerbose != 0)
		{
			State.Invokers = MoveTemp(InvokersNow);
		}

		if (bSendBaseline)
		{
			State.bBaselinePending = true;
			State.BaselineDropsBefore = DropsBeforeBaseline;
			State.BaselineOmitted = Snapshot.OmittedBoxes;
		}

		const FString Frame = FString::Printf(
			TEXT("pending=%d running=%d completed=%llu build_ms=%.3f"),
			Snapshot.Stats.PendingTiles, Snapshot.Stats.RunningTiles,
			Snapshot.CompletedFrame, Snapshot.BuildMillisecondsFrame);
		if (GVerbose != 0 && Frame != State.Frame)
		{
			State.Frame = Frame;
			QueueNavMeshDirtyDebugText(*NavData, FString::Printf(
				TEXT("Frame: %s backlog=%d dropped=%llu"), *Frame, ActiveRecording->Backlog.Num(),
				ActiveRecording->Backlog.GetDroppedRecords(NavData)), ELogVerbosity::Verbose);
		}

		if (bRecording && Now >= State.NextSampleTime)
		{
			State.NextSampleTime = Now + 1. / FMath::Clamp(static_cast<double>(GMetricsRate), 0.1, 60.);
			FNavigationDebugRecord Record;
			Record.Owner = NavData;
			Record.TimeStamp = GetWorldEventTime(*NavData);
				Record.Kind = ENavigationDebugRecordKind::Histogram;
			Record.Histogram = {
				static_cast<double>(ActiveRecording->Backlog.GetDroppedRecords(NavData))};
			EnqueueBacklogRecord(MoveTemp(Record), Now);

			while (!State.PendingIssueIds.IsEmpty())
			{
				const uint32 Id = State.PendingIssueIds.Last();
				if (!QueueNavMeshDirtyDebugText(*NavData, MakeDirtyIssueText(Id, true, State.Issues.FindChecked(Id))))
				{
					break;
				}
				State.PendingIssueIds.Pop(EAllowShrinking::No);
			}
			if (State.PendingIssueIds.IsEmpty())
			{
				RecordDirtyIssues(*NavData, GetNavMeshDirtyIssuesSnapshot(*NavData, Now), State.Issues);
			}
		}
	}

	// Navigation data outside this system's set, such as an unregistered leftover, is never recorded.
	const bool bWriteTileRows = bRecording && GVerbose != 0;
	for (auto Owner = ActiveRecording->PendingTiles.CreateIterator(); Owner; ++Owner)
	{
		const ANavigationData* const NavData = Owner.Key().Get();
		if (!NavData || (NavData->GetWorld() == NavSys.GetWorld()
			&& (!bWriteTileRows || !States.Contains(Owner.Key()))))
		{
			ActiveRecording->PendingTileOrder.Remove(Owner.Key());
			Owner.RemoveCurrent();
		}
	}

	ConfigureBacklog();
	Flush(Now);
#if WITH_RECAST
	for (auto Owner = ActiveRecording->PolygonCompletions.CreateIterator(); Owner; ++Owner)
	{
		const ANavigationData* const NavData = Owner.Key().Get();
		if (!NavData || (NavData->GetWorld() == NavSys.GetWorld() && !States.Contains(Owner.Key())))
		{
			Owner.RemoveCurrent();
		}
	}

	if (ActiveRecording->PreparationFrame != GFrameCounter)
	{
		ActiveRecording->PreparationFrame = GFrameCounter;
		ActiveRecording->PreparedTiles = 0;
	}

	TArray<TWeakObjectPtr<const ANavigationData>> PendingOwners;
	ActiveRecording->PendingTiles.GetKeys(PendingOwners);
	const int32 PreparationLimit = FMath::Min(64, FMath::Max(1, GRecordsPerFrame));
	int32 OwnersWithoutWork = 0;
	while (!PendingOwners.IsEmpty() && ActiveRecording->PreparedTiles < PreparationLimit
		&& OwnersWithoutWork < PendingOwners.Num())
	{
		ActiveRecording->NextPendingOwner %= PendingOwners.Num();
		const TWeakObjectPtr<const ANavigationData> OwnerKey =
			PendingOwners[ActiveRecording->NextPendingOwner++];
		const ARecastNavMesh* const NavMesh = Cast<ARecastNavMesh>(OwnerKey.Get());
		const UWorld* const OwnerWorld = NavMesh ? NavMesh->GetWorld() : nullptr;
		const UNavigationSystemV1* const OwnerNavigationSystem = OwnerWorld ?
			Cast<UNavigationSystemV1>(OwnerWorld->GetNavigationSystem()) : nullptr;
		TMap<FIntPoint, FPendingTile>* const Tiles = ActiveRecording->PendingTiles.Find(OwnerKey);
		TDeque<FIntPoint>* const Order = ActiveRecording->PendingTileOrder.Find(OwnerKey);
		if (!NavMesh || !OwnerNavigationSystem || !OwnerNavigationSystem->NavDataSet.Contains(NavMesh)
			|| !bWriteTileRows || !Tiles || !Order || Order->IsEmpty())
		{
			++OwnersWithoutWork;
			continue;
		}

		OwnersWithoutWork = 0;
		const FIntPoint Coordinate = Order->First();
		Order->PopFirst();
		FPendingTile* const PendingTile = Tiles->Find(Coordinate);
		if (!PendingTile)
		{
			++ActiveRecording->PreparedTiles;
			continue;
		}

		// Preparation consumes its own frame allowance even when no record can enter the FIFO.
		++ActiveRecording->PreparedTiles;
		FPendingTile& Tile = *PendingTile;
		if (Tile.PreparedRecords.IsEmpty())
		{
			AppendPendingTileRecords(*NavMesh, Coordinate, Tile, Tile.PreparedRecords);
			Tile.bPreparedBaseline = Tile.Rows.ContainsByPredicate([](const FPendingTileRow& Row)
			{
				return Row.bBaseline;
			});
			Tile.Rows.Reset();
			Tile.NextPreparedRecord = 0;
		}

		while (Tile.PreparedRecords.IsValidIndex(Tile.NextPreparedRecord))
		{
			FNavigationDebugRecord& Record = Tile.PreparedRecords[Tile.NextPreparedRecord];
			if (ActiveRecording->Backlog.Num() != 0 || ActiveRecording->FrameRecords >= FMath::Max(1, GRecordsPerFrame))
			{
				Record.Owner = NavMesh;
				if (!EnqueueBacklogRecord(MoveTemp(Record), Now))
				{
					break;
				}

				++Tile.NextPreparedRecord;
				continue;
			}

			WriteEventRecord(*NavMesh, Record);
			++ActiveRecording->FrameRecords;
			++Tile.NextPreparedRecord;
		}

		if (!Tile.PreparedRecords.IsValidIndex(Tile.NextPreparedRecord))
		{
			Tile.PreparedRecords.Reset();
			Tile.NextPreparedRecord = 0;
			Tile.bPreparedBaseline = false;
		}

		if (Tile.Rows.IsEmpty() && Tile.PreparedRecords.IsEmpty())
		{
			Tiles->Remove(Coordinate);
		}
		else
		{
			Order->PushLast(Coordinate);
		}

		if (Tiles->IsEmpty())
		{
			ActiveRecording->PendingTiles.Remove(OwnerKey);
			ActiveRecording->PendingTileOrder.Remove(OwnerKey);
		}
	}

#endif

	for (TPair<TWeakObjectPtr<const ANavigationData>, FNavDataState>& Entry : States)
	{
		const ANavigationData* const NavData = Entry.Key.Get();
		FNavDataState& State = Entry.Value;
		if (!NavData || NavData->GetWorld() != NavSys.GetWorld() || !State.bBaselinePending)
		{
			continue;
		}

		bool bPendingBaselineRows = false;
#if WITH_RECAST
		if (const TMap<FIntPoint, FPendingTile>* const PendingTiles = ActiveRecording->PendingTiles.Find(Entry.Key))
		{
			for (const TPair<FIntPoint, FPendingTile>& Tile : *PendingTiles)
			{
				bPendingBaselineRows |= Tile.Value.bPreparedBaseline
					&& Tile.Value.PreparedRecords.IsValidIndex(Tile.Value.NextPreparedRecord);
				bPendingBaselineRows |= Tile.Value.Rows.ContainsByPredicate([](const FPendingTileRow& Row)
				{
					return Row.bBaseline;
				});
			}
		}
#endif
		if (bPendingBaselineRows)
		{
			continue;
		}

		const uint64 Rejected = ActiveRecording->Backlog.GetDroppedRecords(NavData) - State.BaselineDropsBefore;
		const FString End = FString::Printf(
			TEXT("Baseline: state=End truncated=%d dropped=%llu omitted=%d"), Rejected != 0, Rejected, State.BaselineOmitted);
		if (!QueueNavMeshDirtyDebugText(*NavData, End))
		{
			continue;
		}
		State.bBaselinePending = false;
	}

}
