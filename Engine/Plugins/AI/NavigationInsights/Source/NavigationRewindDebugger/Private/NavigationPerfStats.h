// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "HAL/PlatformTime.h"

namespace UE::Navigation::Rewind::Perf
{
	/** Game-thread code paths of the debugger that NavigationRewind.PerfLog times. Slots include nested slots. */
	enum class ESlot : uint8
	{
		ExtensionUpdate,
		ModelRefresh,
		OverlayBody,
		DetailsTick,
		DetailsRefresh,
		DetailsRead,
		DetailsRows,
		DetailsIssues,
		DetailsPathfindIssues,
		DetailsDirtySources,
		CursorRead,
		ViewportTick,
		ViewportPick,
		PathfindInspector,
		CanvasDraw,
		ProviderRead,
		OverlayHighlight,
		ViewportCard,
		ViewportPrepass,
		ViewportSelected,
		Count
	};

	/** True while NavigationRewind.PerfLog is above zero. */
	bool IsEnabled();

	void Record(ESlot Slot, uint64 Cycles);

	/** Logs and resets the totals when the window has elapsed. Call once per frame from the extension update. */
	void LogWindow(int64 StateEvents);
	/** Logs the path tile capture totals since the recording started or ai.debug.nav.Tiles.ResetPathTileStats ran. */
	void LogPathTileStats();
	/** Logs the player-window tile capture and backlog polygon drop totals since the last reset. */
	void LogWindowTileStats();

	/** Snapshot of one TraceLog connection and byte counter sample for window accumulation. */
	struct FTraceConnectionSample
	{
		bool bHasConnection = false;
		uint32 SessionGuid[4] = {0, 0, 0, 0};
		uint32 TraceGuid[4] = {0, 0, 0, 0};
		uint64 BytesSent = 0;
	};

	/** Tracks TraceLog sent bytes across a window, preserving pre-reconnect bytes when the trace GUID changes. */
	struct FTraceBytesSentWindow
	{
		uint64 AccumulatedBytes = 0;
		bool bHasLastSample = false;
		bool bHasLastConnectedSample = false;
		FTraceConnectionSample LastSample;
		FTraceConnectionSample LastConnectedSample;

		void Reset(const FTraceConnectionSample& Sample);
		uint64 Advance(const FTraceConnectionSample& Sample);
	};

	/** Time one slot used in the current window. */
	struct FSlotSnapshot
	{
		FString Name;
		uint64 Calls = 0;
		double TotalMilliseconds = 0.;
		double MaxMilliseconds = 0.;
	};

	/** The totals of the current PerfLog window and the trace volume; the slots are empty while PerfLog is off. */
	struct FWindowSnapshot
	{
		double Seconds = 0.;
		uint64 Frames = 0;
		uint64 TraceBytesSent = 0;
		uint64 TraceBytesEmitted = 0;
		double TraceMemoryMB = 0.;
		TArray<FSlotSnapshot> Slots;
	};

	FWindowSnapshot GetWindowSnapshot();

	/** Adds the time between construction and destruction to a slot; costs one branch while logging is off. */
	class FScope
	{
	public:
		explicit FScope(ESlot InSlot)
			: Slot(InSlot)
			, StartCycles(IsEnabled() ? FPlatformTime::Cycles64() : 0)
		{
		}

		~FScope()
		{
			if (StartCycles)
			{
				Record(Slot, FPlatformTime::Cycles64() - StartCycles);
			}
		}

		FScope(const FScope&) = delete;
		FScope& operator=(const FScope&) = delete;

	private:
		ESlot Slot;
		uint64 StartCycles;
	};
}
