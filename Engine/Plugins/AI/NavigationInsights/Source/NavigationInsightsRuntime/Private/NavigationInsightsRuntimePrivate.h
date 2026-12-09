// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Math/MathFwd.h"
#include "Templates/Function.h"
#include "Trace/Detail/Channel.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/NavigationInsightsTestAccess.h"
#endif

class INavigationDebugObserver;
class ANavigationData;
class ARecastNavMesh;
class UNavigationSystemV1;
struct FGuid;
struct FNavigationDebugRecord;
struct FNavMeshDirtyDebugSnapshot;
struct FNavMeshDirtyIssue;
struct FNavMeshDirtyIssueThresholds;

namespace UE::Navigation
{
	bool IsNavigationInsightsEnabled();
	bool IsNavigationInsightsCollectionRequested();
	bool IsNavigationInsightsActive();
	void PollNavigationInsightsGates();
	void InitializeNavMeshDirtyStatsRequest();
	void InitializeNavigationInsightsGates();
	void ShutdownNavigationInsightsGates();
	/** Schedules collection transitions on the game thread, including channel changes from control threads. */
	void RequestNavigationInsightsGateUpdate();
#if UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED
	class FNavigationInsightsChannel : public UE::Trace::FChannel
	{
	public:
		virtual void OnToggled(bool bNewState) override;
	};
	class FNavigationTilesChannel : public FNavigationInsightsChannel
	{
	public:
		virtual void OnToggled(bool bNewState) override;
	};
	class FNavigationPathfindingChannel : public FNavigationInsightsChannel
	{
	public:
		virtual void OnToggled(bool bNewState) override;
	};
#endif
	bool StartNavigationInsightsCollection();
	void StopNavigationInsightsCollection();
	INavigationDebugObserver& GetNavigationInsightsObserver();
	bool IsNavigationInsightsTileRecentlyBuilt(const ARecastNavMesh& NavMesh, uint64 TileRef);
	double GetNavigationInsightsHistoryStart(const ANavigationData& NavData);
	/** Adds a dirty area that was pending before collection started; it has no source and no start time. */
	void AddNavigationInsightsBaselineDirtyArea(const ANavigationData& NavData, const FBox& Bounds, int32 Flags);
	void StartNavigationDirtyDebugRecording();
	void PollNavigationDirtyDebugRecording();
	void StopNavigationDirtyDebugRecording();
	/** Publishes a new recording generation before channels can admit events; safe on callback threads. */
	uint64 BeginNavigationDirtyDebugRecordingGeneration();
	/** Resends baselines; bNewRecording discards pending records from the preceding trace. Game thread only. */
	void RequestNavigationDirtyDebugResend(bool bNewRecording = false);
	/** Game thread: every recorder writes inactive viewer windows; call before a request turns polygon recording off. */
	void CloseNavigationViewerWindows();
	/** Rewind enables the NavigationEvents channel for its whole recording, independently of polygon recording. */
	bool IsNavigationEventsChannelEnabled();
	void ToggleNavigationEventsChannel(bool bEnabled);

	/** Most editor instances whose camera viewpoints the runtime keeps at once. */
	inline constexpr int32 MaxNavigationEditorViewpoints = 8;
	/** Longest lifetime a viewpoint message can request. */
	inline constexpr double MaxNavigationEditorViewpointLifetime = 60.;

	/**
	 * Keeps one viewpoint per editor until its lifetime passes; zero removes it. Thread safe.
	 * Returns false for an invalid editor, a location that is not finite or outside the world, an invalid lifetime,
	 * or a new editor while MaxNavigationEditorViewpoints unexpired viewpoints are kept.
	 */
	bool SetNavigationEditorViewpoint(const FGuid& EditorInstanceId, const FVector& Location,
		double LifetimeSeconds, double Now);
	/** Uses a numbered viewer label when the recorded name is empty or is the account id. */
	FString GetNavigationPlayerViewerName(const FString& PlayerName, const FString& UniqueId, int32 PlayerIndex);
	void ClearNavigationEditorViewpoints();
	/** Drops expired viewpoints and returns the others with their viewer IDs. Thread safe. */
	TArray<TPair<uint64, FVector>> GetNavigationEditorViewpoints(double Now);
	/** ID of a retained editor viewpoint, or zero if absent; distinct lifetimes never share player or rendered view IDs. */
	uint64 GetNavigationEditorViewerId(const FGuid& EditorInstanceId);

	inline constexpr int32 MaxDirtyIssues = 16;

	/** Replaces output with at most 16 issues; snapshots own expiry and newest-first box ordering. */
	void EvaluateDirtyIssues(const FNavMeshDirtyDebugSnapshot& Snapshot,
		TArray<FNavMeshDirtyIssue>& OutIssues, const FNavMeshDirtyIssueThresholds& Thresholds);
	/**
	 * Updates copied active issues and emits changed or cleared records on the game thread.
	 * Record returns false when it drops the record; that issue keeps its last recorded state and is retried next update.
	 */
	void UpdateDirtyIssueRecords(const TArray<FNavMeshDirtyIssue>& Issues,
		TMap<uint32, FNavMeshDirtyIssue>& Previous,
		TFunctionRef<bool(uint32, bool, const FNavMeshDirtyIssue&)> Record);


}
