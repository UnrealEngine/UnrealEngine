// Copyright Epic Games, Inc. All Rights Reserved.

#include "NavigationPerfStats.h"

#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMemory.h"
#include "NavMesh/NavigationTileDebug.h"
#include "NavigationRewindLog.h"
#include "NavigationStateModel.h"
#include "Trace/Trace.h"

namespace UE::Navigation::Rewind::Perf
{
	static float GPerfLogSeconds = 0.f;
	static FAutoConsoleVariableRef CVarPerfLogSeconds(
		TEXT("NavigationRewind.PerfLog"),
		GPerfLogSeconds,
		TEXT("Seconds per window for logging the game-thread time of the Navigation debugger code paths, the trace bytes written and the process memory. 0 turns it off."),
		ECVF_Default);

	namespace
	{
		struct FSlotTotals
		{
			uint64 Calls = 0;
			uint64 Cycles = 0;
			uint64 MaxCycles = 0;
		};

		constexpr int32 SlotCount = static_cast<int32>(ESlot::Count);
		FSlotTotals GTotals[SlotCount];
		double GWindowStart = 0.;
		uint64 GWindowFrames = 0;
		uint64 GLastBytesSent = 0;
		uint64 GLastBytesEmitted = 0;

		const TCHAR* GetSlotName(int32 Slot)
		{
			static const TCHAR* const Names[SlotCount] = {
				TEXT("ExtensionUpdate"), TEXT("ModelRefresh"), TEXT("OverlayBody"), TEXT("DetailsTick"),
				TEXT("DetailsRefresh"), TEXT("DetailsRead"), TEXT("DetailsRows"), TEXT("DetailsIssues"), TEXT("DetailsPathfindIssues"), TEXT("DetailsDirtySources"), TEXT("CursorRead"), TEXT("ViewportTick"), TEXT("ViewportPick"),
				TEXT("PathfindInspector"), TEXT("CanvasDraw"),
				TEXT("ProviderRead"), TEXT("HistoryTrim"), TEXT("StateFold"), TEXT("OverlayHighlight"),
				TEXT("ViewportCard"), TEXT("ViewportPrepass"), TEXT("ViewportSelected") };
			return Names[Slot];
		}
	}

	bool IsEnabled()
	{
		return GPerfLogSeconds > 0.f;
	}

	void Record(ESlot Slot, uint64 Cycles)
	{
		FSlotTotals& Totals = GTotals[static_cast<int32>(Slot)];
		++Totals.Calls;
		Totals.Cycles += Cycles;
		Totals.MaxCycles = FMath::Max(Totals.MaxCycles, Cycles);
	}

	void LogWindow(int64 StateEvents)
	{
		if (!IsEnabled())
		{
			GWindowStart = 0.;
			return;
		}

		const double Now = FPlatformTime::Seconds();
		if (GWindowStart == 0.)
		{
			GWindowStart = Now;
			GWindowFrames = 0;
			for (FSlotTotals& Totals : GTotals)
			{
				Totals = FSlotTotals();
			}
			FNavigationStateModel::GetWorkCounters() = FNavigationStateWorkCounters();

			UE::Trace::FStatistics Statistics;
			UE::Trace::GetStatistics(Statistics);
			GLastBytesSent = Statistics.BytesSent;
			GLastBytesEmitted = Statistics.BytesEmitted;
			return;
		}

		++GWindowFrames;
		const double Elapsed = Now - GWindowStart;
		if (Elapsed < GPerfLogSeconds)
		{
			return;
		}

		UE::Trace::FStatistics Statistics;
		UE::Trace::GetStatistics(Statistics);
		FPlatformMemoryStats MemoryStats = FPlatformMemory::GetStats();
		UE_LOGF(LogNavigationRewind, Display,
			"NavigationPerf window_s=%.2f frames=%llu events=%lld trace_sent_kb_s=%.1f trace_emitted_kb_s=%.1f "
			"trace_mem_mb=%.1f process_mb=%.1f",
			Elapsed, GWindowFrames, StateEvents,
			(Statistics.BytesSent - FMath::Min(Statistics.BytesSent, GLastBytesSent)) / 1024. / Elapsed,
			(Statistics.BytesEmitted - FMath::Min(Statistics.BytesEmitted, GLastBytesEmitted)) / 1024. / Elapsed,
			Statistics.MemoryUsed / 1048576., MemoryStats.UsedPhysical / 1048576.);
		for (int32 Slot = 0; Slot < SlotCount; ++Slot)
		{
			const FSlotTotals& Totals = GTotals[Slot];
			if (Totals.Calls)
			{
				const double TotalMs = FPlatformTime::ToMilliseconds64(Totals.Cycles);
				UE_LOGF(LogNavigationRewind, Display,
					"NavigationPerf slot=%ls calls=%llu avg_ms=%.4f max_ms=%.3f ms_per_s=%.3f ms_per_frame=%.4f",
					GetSlotName(Slot), Totals.Calls, TotalMs / Totals.Calls,
					FPlatformTime::ToMilliseconds64(Totals.MaxCycles), TotalMs / Elapsed,
					GWindowFrames ? TotalMs / GWindowFrames : 0.);
			}
		}

		LogPathTileStats();
		FNavigationStateWorkCounters& Work = FNavigationStateModel::GetWorkCounters();
		UE_LOGF(LogNavigationRewind, Display,
			"NavigationStateWork folded_events=%lld folded_states=%lld folded_dirty_requests=%lld column_focus_lookups=%lld "
			"focus_tile_visits=%lld inexact_tile_visits=%lld dirty_tile_visits=%lld marked_column_checks=%lld",
			Work.FoldedEvents, Work.FoldedStates, Work.FoldedDirtyRequests, Work.ColumnFocusLookups, Work.FocusTileVisits,
			Work.InexactTileVisits, Work.DirtyTileVisits, Work.MarkedColumnChecks);
		Work = FNavigationStateWorkCounters();
		GWindowStart = Now;
		GWindowFrames = 0;
		GLastBytesSent = Statistics.BytesSent;
		GLastBytesEmitted = Statistics.BytesEmitted;
		for (FSlotTotals& Totals : GTotals)
		{
			Totals = FSlotTotals();
		}
	}

	FWindowSnapshot GetWindowSnapshot()
	{
		FWindowSnapshot Snapshot;
		UE::Trace::FStatistics Statistics;
		UE::Trace::GetStatistics(Statistics);
		Snapshot.TraceBytesSent = Statistics.BytesSent;
		Snapshot.TraceBytesEmitted = Statistics.BytesEmitted;
		Snapshot.TraceMemoryMB = Statistics.MemoryUsed / 1048576.;
		if (!IsEnabled() || GWindowStart == 0.)
		{
			return Snapshot;
		}

		Snapshot.Seconds = FPlatformTime::Seconds() - GWindowStart;
		Snapshot.Frames = GWindowFrames;
		for (int32 Slot = 0; Slot < SlotCount; ++Slot)
		{
			const FSlotTotals& Totals = GTotals[Slot];
			if (Totals.Calls)
			{
				Snapshot.Slots.Add({GetSlotName(Slot), Totals.Calls, FPlatformTime::ToMilliseconds64(Totals.Cycles),
					FPlatformTime::ToMilliseconds64(Totals.MaxCycles)});
			}
		}

		return Snapshot;
	}

	void LogPathTileStats()
	{
		const FNavigationPathTileStats Stats = GetNavigationPathTileStats();
		UE_LOGF(LogNavigationRewind, Display,
			"NavigationPathTiles requests=%lld request_tiles=%lld tiles_merged=%lld requests_dropped_queue=%lld "
			"tiles_dropped_rebuilt=%lld tiles_dropped_pending=%lld tiles_dropped_waiting=%lld pending_peak=%lld "
			"builds=%lld builds_with_bytes=%lld build_bytes=%lld max_build_bytes=%lld blocked_budget=%lld "
			"blocked_rate=%lld blocked_window=%lld",
			Stats.Requests, Stats.RequestTiles, Stats.TilesMerged, Stats.RequestsDroppedQueue,
			Stats.TilesDroppedRebuilt, Stats.TilesDroppedPending, Stats.TilesDroppedWaiting, Stats.PendingPeak,
			Stats.Builds, Stats.BuildsWithBytes, Stats.BuildBytes, Stats.MaxBuildBytes, Stats.BlockedByBudget,
			Stats.BlockedByRate, Stats.BlockedByWindow);
	}
}
