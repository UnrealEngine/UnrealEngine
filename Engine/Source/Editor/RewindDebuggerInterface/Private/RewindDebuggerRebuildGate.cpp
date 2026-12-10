// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RewindDebuggerRebuildGate.h"
#include "HAL/IConsoleManager.h"

namespace RewindDebugger
{

static TAutoConsoleVariable<int32> CVarTrackRebuildGating(
	TEXT("RewindDebugger.TrackRebuildGating"),
	static_cast<int32>(ETrackRebuildGating::VersionsAndInterval),
	TEXT("How much of the Rewind Debugger track rebuild gating is active: 0 off, 1 inputs only, 2 inputs and interval (default).\n")
	TEXT("0: off, every track rebuilds on every update or paint and the track list refreshes every frame.\n")
	TEXT("1: tracks rebuild when one of their inputs moved, with no minimum interval.\n")
	TEXT("2: tracks rebuild when one of their inputs moved, at most once per interval (default)."),
	ECVF_Default);

ETrackRebuildGating GetTrackRebuildGating()
{
	const int32 Value = FMath::Clamp(CVarTrackRebuildGating.GetValueOnGameThread(),
		static_cast<int32>(ETrackRebuildGating::Off),
		static_cast<int32>(ETrackRebuildGating::VersionsAndInterval));
	return static_cast<ETrackRebuildGating>(Value);
}

double GetTracksRefreshIntervalSeconds()
{
	return GetTrackRebuildGating() == ETrackRebuildGating::VersionsAndInterval ? TracksRefreshIntervalSeconds : 0.0;
}

} // namespace RewindDebugger
