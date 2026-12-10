// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationPathfindingObserver.h"

#include "AI/Navigation/NavQueryFilter.h"
#include "AutoRTFM.h"
#if WITH_RECAST
#include "Detour/DetourNavMesh.h"
#endif
#include "HAL/CriticalSection.h"
#include "HAL/PlatformTime.h"
#include "Misc/AssertionMacros.h"
#include "Templates/UnrealTemplate.h"
#include "NavigationData.h"
#include "NavigationSystemTypes.h"
#include "NavMesh/NavMeshPath.h"
#include "NavMesh/RecastNavMesh.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include <atomic>

namespace UE::Navigation::Private
{
	static std::atomic<INavigationPathfindingObserver*> PathfindingObserver{nullptr};
	static FRWLock ObserverLock;
	static uint64 ObserverEpoch = 0;
	static std::atomic<uint64> NextQueryId{1};
	static thread_local uint32 ReadDepth = 0;
	static thread_local uint32 CurrentAsyncId = 0;
	static thread_local TOptional<ENavPathUpdateType::Type> CurrentRepathReason;
	static thread_local FNavigationPathfindingObservation* CurrentObservation = nullptr;
	static thread_local FPathfindingCommitScope::FCommitHandler CurrentCommitHandler = nullptr;

	static uint64 AllocateQueryId()
	{
		return AutoRTFM::Open([]
		{
			return NextQueryId.fetch_add(1, std::memory_order_relaxed);
		});
	}

	class FObserverReadScope
	{
	public:
		FObserverReadScope()
		{
			if (ReadDepth++ == 0)
			{
				ObserverLock.ReadLock();
			}
		}

		~FObserverReadScope()
		{
			if (--ReadDepth == 0)
			{
				ObserverLock.ReadUnlock();
			}
		}

		INavigationPathfindingObserver* GetObserver() const
		{
			return PathfindingObserver.load(std::memory_order_acquire);
		}
	};

	static uint64 CaptureObserverEpoch()
	{
		return AutoRTFM::Open([]
		{
			FObserverReadScope ReadScope;
			return ObserverEpoch;
		});
	}

	class FObservationScope
	{
	public:
		FNavigationPathfindingObservation Observation;

		FObservationScope(const FNavAgentProperties& Agent, const FPathFindingQuery& Query,
			ENavigationPathfindingPurpose Purpose, const UObject* ContextObject = nullptr)
			: Previous(CurrentObservation)
		{
			Observation.Query = &Query;
			Observation.Agent = &Agent;
			Observation.ContextObject = ContextObject;
			Observation.Diagnostics.CostLimit = Query.CostLimit;
			Observation.Id = AllocateQueryId();
			Observation.ParentId = Previous ? Previous->Id : 0;
			Observation.AsyncId = CurrentAsyncId;
			Observation.RepathReason = CurrentRepathReason;
			Observation.Purpose = Purpose;
			if (Query.QueryFilter)
			{
				CapturePathfindingFilter(Observation.Diagnostics, *Query.QueryFilter);
			}

			Observation.StartCycle = FPlatformTime::Cycles64();
			CurrentObservation = &Observation;
			if (AutoRTFM::IsClosed() || CurrentCommitHandler)
			{
				Epoch = CaptureObserverEpoch();
			}
			else
			{
				FObserverReadScope ReadScope;
				if (INavigationPathfindingObserver* const Observer = ReadScope.GetObserver())
				{
					Epoch = ObserverEpoch;
					TGuardValue<FNavigationPathfindingObservation*> CallbackObservation(CurrentObservation, nullptr);
					Observer->OnQueryStarted(Observation);
				}
			}
			Observation.SolveStartCycle = FPlatformTime::Cycles64();
		}

		void Finish(const FPathFindingResult& Result)
		{
#if WITH_RECAST
			TArray<FNavigationPathfindingCorridorMetadata>& Metadata = Observation.CorridorMetadata;
			Metadata.Reset();
			const bool bCaptureCorridorMetadata = Result.Path && AutoRTFM::Open([this]
			{
				FObserverReadScope ReadScope;
				const INavigationPathfindingObserver* const Observer = ReadScope.GetObserver();
				return Observer && Epoch == ObserverEpoch && Observer->ShouldCaptureCorridorMetadata();
			});

			// Fill the metadata in the caller's transaction, so an abort frees its storage with the rest of the scope.
			if (const FNavMeshPath* const MeshPath = bCaptureCorridorMetadata ? Result.Path->CastPath<FNavMeshPath>() : nullptr)
			{
				const ARecastNavMesh* const NavMesh = Cast<ARecastNavMesh>(Observation.Query->NavData.Get());
				const dtNavMesh* const Mesh = NavMesh ? NavMesh->GetRecastMesh() : nullptr;
				Metadata.Reserve(MeshPath->PathCorridor.Num());
				for (const NavNodeRef Ref : MeshPath->PathCorridor)
				{
					FNavigationPathfindingCorridorMetadata& PolygonMetadata = Metadata.AddDefaulted_GetRef();
					if (!Mesh)
					{
						continue;
					}

					PolygonMetadata.TileRef = Mesh->encodePolyId(Mesh->decodePolyIdSalt(Ref), Mesh->decodePolyIdTile(Ref), 0);
					const dtMeshTile* Tile = nullptr;
					const dtPoly* Polygon = nullptr;
					if (dtStatusSucceed(Mesh->getTileAndPolyByRef(Ref, &Tile, &Polygon)) && Tile && Tile->header && Polygon)
					{
						PolygonMetadata.Coordinates = FIntPoint(Tile->header->x, Tile->header->y);
						PolygonMetadata.Area = Polygon->getArea();
						PolygonMetadata.Flags = Polygon->flags;
						PolygonMetadata.bHasCoordinates = true;
					}
				}
			}
#endif

			if (AutoRTFM::IsClosed() || CurrentCommitHandler)
			{
				if (Result.Path)
				{
					FNavigationPathfindingPathSnapshot& Snapshot = Observation.PathSnapshot.Emplace();
					Snapshot.Points = Result.Path->GetPathPoints();
					Snapshot.Cost = Result.Path->GetCost();
					Snapshot.Length = Result.Path->GetLength();
					Snapshot.bPartial = Result.Path->IsPartial();
					Snapshot.bStartNotNavigable = Result.Path->IsErrorStartLocationNonNavigable();
					Snapshot.bEndNotNavigable = Result.Path->IsErrorEndLocationNonNavigable();
					Snapshot.bHasRoutePoints = HasPathfindingRoutePoints(*Result.Path);
#if WITH_RECAST
					if (const FNavMeshPath* const MeshPath = Result.Path->CastPath<FNavMeshPath>())
					{
						Snapshot.Corridor = MeshPath->PathCorridor;
						Snapshot.CorridorCosts = MeshPath->PathCorridorCost;
						const double MeshLength = MeshPath->GetTotalPathLength();
						if (MeshLength > 0. || Snapshot.Length == 0.)
						{
							Snapshot.Length = MeshLength;
						}
					}
#endif
				}

				// Keep transaction-owned paths out of observers until rollback is no longer possible.
				TFunction<void()> CommitCallback = [Agent = *Observation.Agent, Query = *Observation.Query,
					ObservationCopy = Observation, Result, StartEpoch = Epoch,
					WeakContextObject = TWeakObjectPtr<const UObject>(Observation.ContextObject)]() mutable
				{
					ObservationCopy.Agent = &Agent;
					ObservationCopy.Query = &Query;
					ObservationCopy.ContextObject = WeakContextObject.Get();
					FObserverReadScope ReadScope;
					INavigationPathfindingObserver* const Observer = ReadScope.GetObserver();
					if (Observer && StartEpoch == ObserverEpoch)
					{
						TGuardValue<FNavigationPathfindingObservation*> CallbackObservation(CurrentObservation, nullptr);
						Observer->OnQueryStarted(ObservationCopy);
						Observer->OnQueryFinished(ObservationCopy, Result);
					}
				};
				if (CurrentCommitHandler)
				{
					CurrentCommitHandler(MoveTemp(CommitCallback));
				}
				else
				{
					AutoRTFM::OnCommit(MoveTemp(CommitCallback));
				}

				return;
			}

			FObserverReadScope ReadScope;
			INavigationPathfindingObserver* const Observer = ReadScope.GetObserver();
			if (Observer && Epoch == ObserverEpoch)
			{
				TGuardValue<FNavigationPathfindingObservation*> CallbackObservation(CurrentObservation, nullptr);
				Observer->OnQueryFinished(Observation, Result);
			}
		}

		~FObservationScope()
		{
			CurrentObservation = Previous;
		}

	private:
		FNavigationPathfindingObservation* Previous;
		uint64 Epoch = 0;
	};
}

namespace UE::Navigation
{
#if UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED
	bool IsPathfindingObserved()
	{
		return Private::PathfindingObserver.load(std::memory_order_relaxed) != nullptr;
	}
#endif

	bool RegisterPathfindingObserver(INavigationPathfindingObserver& Observer)
	{
#if UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED
		if (!ensureMsgf(Private::ReadDepth == 0, TEXT("Cannot register during a pathfinding callback.")))
		{
			return false;
		}

		Private::ObserverLock.WriteLock();
		INavigationPathfindingObserver* const Existing = Private::PathfindingObserver.load(std::memory_order_relaxed);
		const bool bAccepted = !Existing || Existing == &Observer;
		if (bAccepted)
		{
			if (!Existing)
			{
				++Private::ObserverEpoch;
			}

			Private::PathfindingObserver.store(&Observer, std::memory_order_release);
		}

		Private::ObserverLock.WriteUnlock();
		return bAccepted;
#else
		return false;
#endif
	}

	void InvalidatePathfindingObserverEpoch(INavigationPathfindingObserver& Observer)
	{
		if (!ensureMsgf(Private::ReadDepth == 0, TEXT("Cannot invalidate during a pathfinding callback.")))
		{
			return;
		}

		Private::ObserverLock.WriteLock();
		if (Private::PathfindingObserver.load(std::memory_order_relaxed) == &Observer)
		{
			++Private::ObserverEpoch;
			Observer.OnEpochInvalidated();
		}
		Private::ObserverLock.WriteUnlock();
	}

	void UnregisterPathfindingObserver(INavigationPathfindingObserver& Observer)
	{
		if (!ensureMsgf(Private::ReadDepth == 0, TEXT("Cannot unregister during a pathfinding callback.")))
		{
			return;
		}

		Private::ObserverLock.WriteLock();
		if (Private::PathfindingObserver.load(std::memory_order_relaxed) == &Observer)
		{
			Private::PathfindingObserver.store(nullptr, std::memory_order_release);
		}

		Private::ObserverLock.WriteUnlock();
	}

	FPathFindingResult ObservePathfinding(const FNavAgentProperties& Agent,
		const FPathFindingQuery& Query, ENavigationPathfindingPurpose Purpose,
		FPathFindingResult (*Implementation)(const FNavAgentProperties&, const FPathFindingQuery&))
	{
		Private::FObservationScope Scope(Agent, Query, Purpose);
		FPathFindingResult Result = Implementation(Agent, Query);
		Scope.Observation.EndCycle = FPlatformTime::Cycles64();
		Scope.Finish(Result);
		return Result;
	}

	FPathFindingResult ObservePathfindingCallback(const FNavAgentProperties& Agent,
		const FPathFindingQuery& Query, TFunctionRef<FPathFindingResult()> Implementation)
	{
		if (Private::CurrentObservation)
		{
			return Implementation();
		}

		Private::FObservationScope Scope(Agent, Query, ENavigationPathfindingPurpose::BackendFallback);
		FPathFindingResult Result = Implementation();
		Scope.Observation.EndCycle = FPlatformTime::Cycles64();
		Scope.Finish(Result);
		return Result;
	}

	bool ObservePathfindingTest(const FNavAgentProperties& Agent,
		const FPathFindingQuery& Query, ENavigationPathfindingPurpose Purpose, int32* NumVisitedNodes,
		bool (*Implementation)(const FNavAgentProperties&, const FPathFindingQuery&, int32*))
	{
		Private::FObservationScope Scope(Agent, Query, Purpose);
		int32 VisitedNodes = NumVisitedNodes ? *NumVisitedNodes : 0;
		const bool bResult = Implementation(Agent, Query, &VisitedNodes);
		Scope.Observation.Diagnostics.QueryNodes = VisitedNodes;
		if (NumVisitedNodes)
		{
			*NumVisitedNodes = VisitedNodes;
		}

		Scope.Observation.EndCycle = FPlatformTime::Cycles64();
		Scope.Finish(FPathFindingResult(bResult ? ENavigationQueryResult::Success : ENavigationQueryResult::Fail));
		return bResult;
	}

	void ObservePathfindingRejection(const FNavAgentProperties& Agent, const FPathFindingQuery& Query,
		const UObject* ContextObject, ENavigationPathfindingPurpose Purpose)
	{
		Private::FObservationScope Scope(Agent, Query, Purpose, ContextObject);
		Scope.Observation.Diagnostics.Stage = ENavigationPathfindingStage::NoNavigationData;
		Scope.Observation.EndCycle = Scope.Observation.StartCycle;
		Scope.Finish(FPathFindingResult(ENavigationQueryResult::Error));
	}

	TFunction<void()> MakePathfindingRejectedAttemptCallback(const FNavigationPathfindingRejectedAttempt& Attempt)
	{
		TPair<uint64, TOptional<double>> Capture;
		AutoRTFM::Open([&Capture]
		{
			Private::FObserverReadScope ReadScope;
			const INavigationPathfindingObserver* const Observer = ReadScope.GetObserver();
			Capture.Key = Private::ObserverEpoch;
			Capture.Value = Observer ? Observer->CaptureRejectedAttemptTime() : TOptional<double>();
		});
		FNavigationPathfindingRejectedAttempt CapturedAttempt = Attempt;
		CapturedAttempt.RecordingTime = Capture.Value;
		const uint64 StartEpoch = Capture.Key;
		const uint64 Id = Private::AllocateQueryId();
		const uint64 Cycle = FPlatformTime::Cycles64();
		return [AttemptCopy = MoveTemp(CapturedAttempt), Id, Cycle, StartEpoch,
			WeakOwner = TWeakObjectPtr<const UObject>(Attempt.Owner)]() mutable
		{
			AttemptCopy.Owner = WeakOwner.Get();
			Private::FObserverReadScope ReadScope;
			INavigationPathfindingObserver* const Observer = ReadScope.GetObserver();
			if (Observer && StartEpoch == Private::ObserverEpoch)
			{
				Observer->OnAttemptRejected(Id, Cycle, AttemptCopy);
			}
		};
	}

	void ObserveAsyncPathfinding(const FAsyncPathFindingQuery& Query,
		ENavigationPathfindingAsyncStage Stage)
	{
		const uint64 Cycle = FPlatformTime::Cycles64();
		if (AutoRTFM::IsClosed())
		{
			const uint64 StartEpoch = Private::CaptureObserverEpoch();
			AutoRTFM::OnCommit([Query, Stage, Cycle, StartEpoch]
			{
				Private::FObserverReadScope ReadScope;
				INavigationPathfindingObserver* const Observer = ReadScope.GetObserver();
				if (Observer && StartEpoch == Private::ObserverEpoch)
				{
					Observer->OnAsyncQuery(Query, Stage, Cycle);
				}
			});

			return;
		}

		Private::FObserverReadScope ReadScope;
		if (INavigationPathfindingObserver* const Observer = ReadScope.GetObserver())
		{
			Observer->OnAsyncQuery(Query, Stage, Cycle);
		}
	}

#if WITH_RECAST
	void ObservePathInvalidation(const ANavigationData& NavData,
		const FNavigationPath& Path, TConstArrayView<FNavTileRef> ChangedTiles)
	{
		if (AutoRTFM::IsClosed())
		{
			const uint64 StartEpoch = Private::CaptureObserverEpoch();
			AutoRTFM::OnCommit([WeakNavData = TWeakObjectPtr<const ANavigationData>(&NavData),
				SharedPath = Path.AsShared(),
				ChangedTilesCopy = TArray<FNavTileRef>(ChangedTiles), StartEpoch]
			{
				Private::FObserverReadScope ReadScope;
				INavigationPathfindingObserver* const Observer = ReadScope.GetObserver();
				const ANavigationData* const CommittedNavData = WeakNavData.Get();
				if (Observer && StartEpoch == Private::ObserverEpoch && CommittedNavData)
				{
					Observer->OnPathInvalidated(*CommittedNavData, *SharedPath, ChangedTilesCopy);
				}
			});

			return;
		}

		Private::FObserverReadScope ReadScope;
		if (INavigationPathfindingObserver* const Observer = ReadScope.GetObserver())
		{
			Observer->OnPathInvalidated(NavData, Path, ChangedTiles);
		}
	}
#endif

	FNavigationPathfindingDiagnostics* GetPathfindingDiagnostics()
	{
		return Private::CurrentObservation ? &Private::CurrentObservation->Diagnostics : nullptr;
	}


	bool HasPathfindingRoutePoints(const FNavigationPath& Path)
	{
		if (!Path.IsReady())
		{
			return false;
		}

#if WITH_RECAST
		const FNavMeshPath* const MeshPath = Path.CastPath<FNavMeshPath>();
		if (MeshPath)
		{
			if (MeshPath->IsStringPulled())
			{
				return true;
			}

			// Single-polygon partial postprocessing produces its boundary endpoint without string pulling.
			const TArray<FNavPathPoint>& Points = MeshPath->GetPathPoints();
			return MeshPath->IsPartial() && MeshPath->PathCorridor.Num() == 1 && Points.Num() == 2
				&& Points[0].NodeRef == MeshPath->PathCorridor[0] && Points[1].NodeRef == MeshPath->PathCorridor[0];
		}
#endif

		return true;
	}

	void CapturePathfindingFilter(FNavigationPathfindingDiagnostics& Diagnostics,
		const FNavigationQueryFilter& Filter)
	{
		if (!Filter.GetImplementation())
		{
			return;
		}

		Filter.GetAllAreaCosts(Diagnostics.AreaCosts, Diagnostics.EnteringCosts, 64);
		Diagnostics.MaxSearchNodes = Filter.GetMaxSearchNodes();
		Diagnostics.HeuristicScale = Filter.GetHeuristicScale();
		Diagnostics.IncludeFlags = Filter.GetIncludeFlags();
		Diagnostics.ExcludeFlags = Filter.GetExcludeFlags();
		Diagnostics.bBacktracking = Filter.IsBacktrackingEnabled();
		Diagnostics.bHasFilter = true;
	}

	FPathfindingCommitScope::FPathfindingCommitScope(FCommitHandler InHandler)
		: PreviousHandler(Private::CurrentCommitHandler)
	{
		Private::CurrentCommitHandler = InHandler;
	}

	FPathfindingCommitScope::~FPathfindingCommitScope()
	{
		Private::CurrentCommitHandler = PreviousHandler;
	}

	FPathfindingRequestScope::FPathfindingRequestScope(uint32 AsyncId, TOptional<ENavPathUpdateType::Type> RepathReason)
		: PreviousAsyncId(Private::CurrentAsyncId), PreviousRepathReason(Private::CurrentRepathReason)
	{
		Private::CurrentAsyncId = AsyncId;
		Private::CurrentRepathReason = RepathReason;
	}

	FPathfindingRequestScope::~FPathfindingRequestScope()
	{
		Private::CurrentAsyncId = PreviousAsyncId;
		Private::CurrentRepathReason = PreviousRepathReason;
	}
}

