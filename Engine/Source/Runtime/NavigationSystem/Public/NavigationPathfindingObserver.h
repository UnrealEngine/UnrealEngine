// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AI/Navigation/NavigationTypes.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Math/Vector.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "Trace/Config.h"

class ANavigationData;
class UObject;
struct FAsyncPathFindingQuery;
struct FNavigationPath;
struct FNavigationQueryFilter;
struct FNavAgentProperties;
struct FNavTileRef;
struct FPathFindingQuery;
struct FPathFindingResult;

enum class ENavigationPathfindingRejectionReason : uint8
{
	None,
	InvalidContext,
	NoWorld,
	NoNavigationProvider,
	NoNavigationSystem,
	NoNavigationData
};

/** A rejected caller attempt for which no engine solve was dispatched. */
struct FNavigationPathfindingRejectedAttempt
{
	const UObject* Owner = nullptr;
	FVector Start = FVector::ZeroVector;
	FVector End = FVector::ZeroVector;
	ENavigationPathfindingRejectionReason Reason = ENavigationPathfindingRejectionReason::None;
	FString CallerResultLabel;
	double GameTime = 0.;
	/** Observer clock captured before a rejected attempt's commit callback can be deferred. */
	TOptional<double> RecordingTime;
};

enum class ENavigationPathfindingStage : uint8
{
	Unknown,
	NoNavigationData,
	Backend,
	Filter,
	StartProjection,
	EndProjection,
	Search,
	Complete
};

enum class ENavigationPathfindingPurpose : uint8
{
	Path,
	HierarchicalPath,
	Test,
	HierarchicalTest,
	BackendFallback
};

enum class ENavigationPathfindingAsyncStage : uint8
{
	Queued,
	Solve,
	Delivery,
	Cancelled
};

/** Effective values copied before a backend's query/filter storage can be reused. */
struct FNavigationPathfindingDiagnostics
{
	FVector Extent = FVector::ZeroVector;
	FVector ProjectedStart = FVector::ZeroVector;
	FVector ProjectedEnd = FVector::ZeroVector;
	uint64 StartPoly = 0;
	uint64 EndPoly = 0;
	uint32 Status = 0;
	int32 NodePoolCount = 0;
	int32 QueryNodes = 0;
	uint32 MaxSearchNodes = 0;
	double CostLimit = 0.;
	float HeuristicScale = 0.f;
	uint16 IncludeFlags = 0;
	uint16 ExcludeFlags = 0;
	float AreaCosts[64] = {};
	float EnteringCosts[64] = {};
	bool bHasFilter = false;
	bool bHasRecastFilter = false;
	bool bIsVirtualFilter = false;
	bool bBacktracking = false;
	bool bOutOfNodes = false;
	bool bHasStartProjection = false;
	bool bHasEndProjection = false;
	ENavigationPathfindingStage Stage = ENavigationPathfindingStage::Unknown;
};

/** Polygon metadata captured before tile storage can change after a solve. */
struct FNavigationPathfindingCorridorMetadata
{
	NavNodeRef TileRef = 0;
	FIntPoint Coordinates = FIntPoint::ZeroValue;
	uint8 Area = 0;
	bool bHasCoordinates = false;
	/** Polygon flags at solve time. */
	uint16 Flags = 0;
};

/** Path values captured before later solves can reuse the same path inside a transaction. */
struct FNavigationPathfindingPathSnapshot
{
	TArray<FNavPathPoint> Points;
	TArray<NavNodeRef> Corridor;
	TArray<FVector::FReal> CorridorCosts;
	double Cost = 0.;
	double Length = 0.;
	bool bPartial = false;
	/** False when the path contains endpoint chords instead of a traversable route. */
	bool bHasRoutePoints = true;
	bool bStartNotNavigable = false;
	bool bEndNotNavigable = false;
};

/** Borrowed query data; only valid during the callback. Nested solves have distinct IDs. */
struct FNavigationPathfindingObservation
{
	const FPathFindingQuery* Query = nullptr;
	const FNavAgentProperties* Agent = nullptr;
	const UObject* ContextObject = nullptr;
	uint64 Id = 0;
	uint64 ParentId = 0;
	uint64 StartCycle = 0;
	/** Start of the solve after observer preparation; zero for manually supplied observations. */
	uint64 SolveStartCycle = 0;
	uint64 EndCycle = 0;
	uint32 AsyncId = 0;
	TOptional<ENavPathUpdateType::Type> RepathReason;
	ENavigationPathfindingPurpose Purpose = ENavigationPathfindingPurpose::Path;
	FNavigationPathfindingDiagnostics Diagnostics;
	TArray<FNavigationPathfindingCorridorMetadata> CorridorMetadata;
	TOptional<FNavigationPathfindingPathSnapshot> PathSnapshot;
};

/** Callbacks can run concurrently. Unregister drains them; never unregister from a callback. */
class INavigationPathfindingObserver
{
public:
	virtual ~INavigationPathfindingObserver() = default;
	/** Runs with callbacks drained; never register, unregister, or run an observed pathfinding query from this callback. */
	virtual void OnEpochInvalidated()
	{
	}

	virtual void OnQueryStarted(FNavigationPathfindingObservation& Observation)
	{
	}

	/** Opts a recording observer into solve-time corridor metadata capture. */
	virtual bool ShouldCaptureCorridorMetadata() const
	{
		return false;
	}

	/** When PathSnapshot is present, read its captured values; Result.Path retains the logical path identity and may have been reused. */
	virtual void OnQueryFinished(const FNavigationPathfindingObservation& Observation,
		const FPathFindingResult& Result) = 0;

	virtual void OnAttemptRejected(uint64 Id, uint64 Cycle, const FNavigationPathfindingRejectedAttempt& Attempt)
	{
	}

	/** Supplies recording elapsed time for attempts without a world clock; runs before commit deferral. */
	virtual TOptional<double> CaptureRejectedAttemptTime() const
	{
		return {};
	}

	virtual void OnAsyncQuery(const FAsyncPathFindingQuery& Query,
		ENavigationPathfindingAsyncStage Stage, uint64 Cycle)
	{
	}

#if WITH_RECAST
	virtual void OnPathInvalidated(const ANavigationData& NavData, const FNavigationPath& Path,
		TConstArrayView<FNavTileRef> ChangedTiles)
	{
	}
#endif
};

namespace UE::Navigation
{
#if UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED
	/** Returns true while a pathfinding observer is registered. Safe on any thread. */
	NAVIGATIONSYSTEM_API bool IsPathfindingObserved();
#else
	inline bool IsPathfindingObserved()
	{
		return false;
	}
#endif

	/** Registration is serialized with callbacks. Returns false if another observer is active or tracing is disabled. */
	NAVIGATIONSYSTEM_API bool RegisterPathfindingObserver(INavigationPathfindingObserver& Observer);
	/** Drains callbacks; solves finishing after unregister cannot call the removed observer. */
	NAVIGATIONSYSTEM_API void UnregisterPathfindingObserver(INavigationPathfindingObserver& Observer);
	/** Invalidates deferred callbacks when the registered owner begins a new recording session. */
	NAVIGATIONSYSTEM_API void InvalidatePathfindingObserverEpoch(INavigationPathfindingObserver& Observer);
	NAVIGATIONSYSTEM_API FPathFindingResult ObservePathfinding(const FNavAgentProperties& Agent,
		const FPathFindingQuery& Query, ENavigationPathfindingPurpose Purpose,
		FPathFindingResult (*Implementation)(const FNavAgentProperties&, const FPathFindingQuery&));
	NAVIGATIONSYSTEM_API bool ObservePathfindingTest(const FNavAgentProperties& Agent,
		const FPathFindingQuery& Query, ENavigationPathfindingPurpose Purpose, int32* NumVisitedNodes,
		bool (*Implementation)(const FNavAgentProperties&, const FPathFindingQuery&, int32*));
	/** Observes a direct backend call that does not pass through a navigation-data dispatcher. */
	NAVIGATIONSYSTEM_API FPathFindingResult ObservePathfindingCallback(const FNavAgentProperties& Agent,
		const FPathFindingQuery& Query, TFunctionRef<FPathFindingResult()> Implementation);
	NAVIGATIONSYSTEM_API void ObservePathfindingRejection(const FNavAgentProperties& Agent,
		const FPathFindingQuery& Query, const UObject* ContextObject = nullptr,
		ENavigationPathfindingPurpose Purpose = ENavigationPathfindingPurpose::Path);
	/** Captures recording identity and time now; invoke only after the caller's transaction commits. */
	NAVIGATIONSYSTEM_API TFunction<void()> MakePathfindingRejectedAttemptCallback(const FNavigationPathfindingRejectedAttempt& Attempt);
	NAVIGATIONSYSTEM_API void ObserveAsyncPathfinding(const FAsyncPathFindingQuery& Query,
		ENavigationPathfindingAsyncStage Stage);
#if WITH_RECAST
	NAVIGATIONSYSTEM_API void ObservePathInvalidation(const ANavigationData& NavData,
		const FNavigationPath& Path, TConstArrayView<FNavTileRef> ChangedTiles);
#endif
	/** Called only after the relaxed gate succeeds; returns the innermost solve's diagnostics. */
	NAVIGATIONSYSTEM_API FNavigationPathfindingDiagnostics* GetPathfindingDiagnostics();
	/** Whether postprocessing produced route points rather than unsmoothed endpoint placeholders. */
	NAVIGATIONSYSTEM_API bool HasPathfindingRoutePoints(const FNavigationPath& Path);
	NAVIGATIONSYSTEM_API void CapturePathfindingFilter(FNavigationPathfindingDiagnostics& Diagnostics,
		const FNavigationQueryFilter& Filter);

	/** Defers nested solve callbacks through the caller's transaction system. */
	class FPathfindingCommitScope
	{
	public:
		/** A plain function pointer, so callers can open a scope on every solve without allocating. */
		using FCommitHandler = void (*)(TFunction<void()>&&);
		NAVIGATIONSYSTEM_API explicit FPathfindingCommitScope(FCommitHandler InHandler);
		NAVIGATIONSYSTEM_API ~FPathfindingCommitScope();
		FPathfindingCommitScope(const FPathfindingCommitScope&) = delete;
		FPathfindingCommitScope& operator=(const FPathfindingCommitScope&) = delete;

	private:
		FCommitHandler PreviousHandler;
	};

	/** Associates async/repath metadata with nested dispatchers without retaining query storage. */
	class FPathfindingRequestScope
	{
	public:
		NAVIGATIONSYSTEM_API explicit FPathfindingRequestScope(uint32 AsyncId, TOptional<ENavPathUpdateType::Type> RepathReason = {});
		NAVIGATIONSYSTEM_API ~FPathfindingRequestScope();
		FPathfindingRequestScope(const FPathfindingRequestScope&) = delete;
		FPathfindingRequestScope& operator=(const FPathfindingRequestScope&) = delete;

	private:
		uint32 PreviousAsyncId;
		TOptional<ENavPathUpdateType::Type> PreviousRepathReason;
	};
}

