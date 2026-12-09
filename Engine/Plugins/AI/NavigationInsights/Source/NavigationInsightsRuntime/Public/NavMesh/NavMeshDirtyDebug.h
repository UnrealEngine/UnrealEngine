// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NavMesh/NavMeshDirtyStats.h"


#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Math/Box.h"
#include "Math/IntPoint.h"
#include "NavMesh/NavigationHistogram.h"
#include "NavMesh/NavigationTileDebug.h"
#include "Logging/LogVerbosity.h"
#include "UObject/WeakObjectPtrTemplates.h"

class ANavigationData;
class ARecastNavMesh;
class UNavigationSystemV1;
struct FNavigationDebugRecord;

/** Metadata is copied so consumers never retain navigation objects during playback. */
struct FNavMeshDirtyDebugInfo
{
	FString ActorName;
	FString ClassName;
	FString AgentName;
	FString GenerationMode;
	FBox Bounds = FBox(ForceInit);
	float AgentRadius = 0.f;
	float AgentHeight = 0.f;
	float AgentStepHeight = 0.f;
	/** Actual square Detour width, or the configured display size when the grid is unavailable. */
	double TileSize = 0.;
	/** Complete Detour tile-grid metadata in Recast axes and world units. */
	double RecastOrigin[3] = {};
	float CellSize = 0.f;
	float CellHeight = 0.f;
	int32 SupportedAgentIndex = INDEX_NONE;
	int32 ActiveTiles = 0;
	int32 MaxTiles = 0;
	uint64 MemoryBytes = 0;
	bool bDefault = false;
	bool bRuntimeGeneration = false;
	bool bInvokerGeneration = false;
	bool bBuildingLocked = false;
	bool bHasRecastGrid = false;
};

enum class ENavMeshDirtyIssueKind : uint8
{
	PersistentSource,
	GrowingQueue,
	SlowTile,
	LargeDirtyArea
};

/** Copied issue data for Issue rows. */
struct FNavMeshDirtyIssue
{
	bool bSpawnedAtRuntime = false;
	FBox Bounds = FBox(ForceInit);
	FString Message;
	FString Rule;
	FString Fix;
	FString SourceName;
	FString SourcePath;
	uint32 SourceId = 0;
	FIntPoint Tile = FIntPoint::ZeroValue;
	bool bHasTile = false;
	ENavMeshDirtyIssueKind Kind = ENavMeshDirtyIssueKind::PersistentSource;
};

/** Explicit thresholds keep value-only evaluation independent of console state. */
struct FNavMeshDirtyIssueThresholds
{
	int32 ActiveBuckets60Seconds = 10;
	int32 QueueGrowingBuckets = 3;
	float WaitMilliseconds = 5000.f;
	int32 TileMarks = 64;
};

namespace UE::Navigation
{
#if WITH_DEV_AUTOMATION_TESTS
	struct FNavigationRecordingTestState
	{
		int32 QueuedRecords = 0;
		int32 FrameRecords = 0;
		int32 OwnerDropEntries = 0;
		uint64 DroppedRecords = 0;
		int32 ExpiredPolygons = 0;
		int32 PendingTiles = 0;
		int32 PreparedTiles = 0;
		int32 ResendOwners = 0;
	};

	/** Test-only access to the production queue and shared frame allowance. */
	struct FNavigationRecordingTestAccess
	{
		NAVIGATIONINSIGHTSRUNTIME_API static bool Enqueue(FNavigationDebugRecord&& Record, double Now);
		NAVIGATIONINSIGHTSRUNTIME_API static void Flush(double Now);
		NAVIGATIONINSIGHTSRUNTIME_API static FNavigationRecordingTestState GetState();
		NAVIGATIONINSIGHTSRUNTIME_API static int32 GetPendingTileCount(const ANavigationData& NavData);
		NAVIGATIONINSIGHTSRUNTIME_API static TArray<FString> GetQueuedTexts();
		/** Rows the coalesced tile state would write now, without writing or removing them. */
		NAVIGATIONINSIGHTSRUNTIME_API static TArray<FString> GetPendingTileTexts();
		/** Time stamps of the rows GetPendingTileTexts returns, in the same order. */
		NAVIGATIONINSIGHTSRUNTIME_API static TArray<double> GetPendingTileRecordTimeStamps();
		NAVIGATIONINSIGHTSRUNTIME_API static TArray<double> GetPendingTileTimeStamps();
		NAVIGATIONINSIGHTSRUNTIME_API static TArray<FNavMeshDirtyDebugBox> GetPolygonCompletions(const ANavigationData& NavData);
		/** True once the recording sent the dirty-area baseline of NavData; false when no state exists. */
		NAVIGATIONINSIGHTSRUNTIME_API static bool IsDirtyBaselineComplete(const ANavigationData& NavData);
	};
#endif

	/** Game-thread metadata gathering. Tile counts are sampled rather than computed on every frame. */
	NAVIGATIONINSIGHTSRUNTIME_API FNavMeshDirtyDebugInfo GatherNavMeshDirtyDebugInfo(
		const ANavigationData& NavData, const UNavigationSystemV1* NavSys = nullptr);
	NAVIGATIONINSIGHTSRUNTIME_API FString QuoteNavMeshDirtyDebugString(const FString& Value);
	/**
	 * Copies a text row into the shared FIFO; callers choose a kind prefix from the recording contract.
	 * Returns false when the record is not queued: recording is off, Verbose rows are disabled, or the backlog is full.
	 */
	NAVIGATIONINSIGHTSRUNTIME_API bool QueueNavMeshDirtyDebugText(const ANavigationData& NavData,
		FString Text, ELogVerbosity::Type Verbosity = ELogVerbosity::Log);
	/**
	 * Game-thread event feed. Dirty areas join the shared FIFO; tile events keep only the latest state per tile until
	 * the recorder writes it, so a full rebuild cannot overflow the FIFO.
	 */
	NAVIGATIONINSIGHTSRUNTIME_API void RecordNavMeshDirtyDebugEvent(
		const ARecastNavMesh& NavMesh, const FNavMeshDirtyDebugBox& Event, bool bBaseline = false);
	/** Appends bounded continuations of a dirty request's exact marked columns to the shared FIFO. */
	NAVIGATIONINSIGHTSRUNTIME_API void RecordNavMeshDirtyMarkedTiles(const ARecastNavMesh& NavMesh,
		const FNavMeshDirtyDebugBox& Event, TConstArrayView<FIntPoint> MarkedTiles, bool bBaseline = false);
	/** Game-thread removal of one tile layer, or of the layerless placeholder for INDEX_NONE, in event order. */
	NAVIGATIONINSIGHTSRUNTIME_API void RecordNavMeshDirtyDebugTileRemoval(
		const ARecastNavMesh& NavMesh, const FIntPoint& Tile, int32 Layer);
}

/** One game-thread recorder per navigation system; state contains weak identities and copied values only. */
class FNavigationDirtyDebugRecorder
{
public:
	/** Game-thread sink teardown without navigation queries; false means no recording sink remains. */
	NAVIGATIONINSIGHTSRUNTIME_API bool PollRecordingSinks();
	NAVIGATIONINSIGHTSRUNTIME_API void Tick(UNavigationSystemV1& NavSys);
	NAVIGATIONINSIGHTSRUNTIME_API void RecordRemoval(const ANavigationData& NavData);
	/** Invalidates an existing polygon baseline before a concrete layer is removed. */
	NAVIGATIONINSIGHTSRUNTIME_API void RecordTileRemoval(
		const ARecastNavMesh& NavMesh, const FIntPoint& Tile, int32 Layer);
	/** Writes inactive viewer windows at once; call while the polygon channel is still enabled, before it turns off. */
	NAVIGATIONINSIGHTSRUNTIME_API void CloseViewerWindows();

private:
#if WITH_DEV_AUTOMATION_TESTS
	friend struct UE::Navigation::FNavigationInsightsTestAccess;
	friend class FNavigationVerboseStateTest;
#endif
	struct FNavDataState
	{
		uint64 LastSequence = 0;
		double NextSampleTime = 0.;
		FString Settings;
		FString Areas;
		FString Frame;
		FNavMeshDirtyDebugInfo Info;
		bool bInfoPending = false;
		bool bBaselinePending = false;
		uint64 BaselineDropsBefore = 0;
		int32 BaselineOmitted = 0;
		TMap<uint32, FBox> Bounds;
		struct FInvokerState
		{
			FVector Location = FVector::ZeroVector;
			float GenerationRadius = 0.f;
			float RemovalRadius = 0.f;
		};
		TMap<uint32, FInvokerState> Invokers;
		/** Last recorded issues by identity; a new recording starts without them. */
		TMap<uint32, FNavMeshDirtyIssue> Issues;
		TArray<uint32> PendingIssueIds;
		FNavigationTileDebugRecorder Tiles;
	};
	TMap<TWeakObjectPtr<const ANavigationData>, FNavDataState> States;
	bool bWasRecording = false;
	bool bWasVerboseRecording = false;
	bool bWasTilesRecording = false;
	uint32 LastResendGeneration = 0;
	uint64 LastRecordingGeneration = 0;
};
