// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationInsightsLibrary.h"

#include "IRewindDebugger.h"
#include "Kismet/KismetSystemLibrary.h"
#include "NavigationEventReadModel.h"
#include "NavigationInsightsApi.h"
#include "NavigationMeshActivity.h"
#include "NavigationPathfindingViewModel.h"
#include "NavigationRecordingControl.h"
#include "NavigationRewindSettings.h"
#include "NavigationStateModel.h"
#include "SNavigationViewportOverlay.h"
#include "ToolsetCore/ToolsetPermissionProvider.h"
#include "TraceServices/Model/AnalysisSession.h"

namespace UE::Navigation::Rewind::Api
{
	static_assert(static_cast<uint8>(ENavigationPolygonControlState::TimedOut) == static_cast<uint8>(ENavigationInsightsPolygonRecordingState::TimedOut));
	static_assert(static_cast<uint8>(ENavigationPolygonControlState::Armed) == static_cast<uint8>(ENavigationInsightsPolygonRecordingState::Armed));

	namespace
	{
		constexpr int32 CardTabCount = 10;

		/** Reports Error to the Python, Blueprint or tool call that called the library, and returns the empty value of the call. */
		template <typename ResultType>
		ResultType Fail(const FString& Error)
		{
			UKismetSystemLibrary::RaiseScriptError(Error);
			return ResultType();
		}

		/** What a library call needs: the running debugger module, the Rewind Debugger and the refreshed read model. */
		struct FContext
		{
			INavigationInsightsHost* Host = nullptr;
			IRewindDebugger* Debugger = nullptr;
			FNavigationEventReadModel* Model = nullptr;
		};

		bool GetDebugger(FContext& OutContext, FString& OutError)
		{
			OutContext.Host = GetHost();
			if (!OutContext.Host)
			{
				OutError = TEXT("The Navigation Insights module is not running");
				return false;
			}

			OutContext.Debugger = IRewindDebugger::Instance();
			if (!OutContext.Debugger)
			{
				OutError = TEXT("The Rewind Debugger is not available");
				return false;
			}

			return true;
		}

		/** Finds the debugger and its analysis session, and reads the session's providers into the model. */
		bool GetSessionContext(FContext& OutContext, FString& OutError)
		{
			if (!GetDebugger(OutContext, OutError))
			{
				return false;
			}
			if (!OutContext.Debugger->GetAnalysisSession())
			{
				OutError = TEXT("No Rewind Debugger analysis session is open");
				return false;
			}

			OutContext.Host->RefreshModel(OutContext.Debugger);
			OutContext.Model = &OutContext.Host->GetModel();
			return true;
		}

		/** A negative time stands for the rewind cursor time. */
		bool ResolveTime(const FContext& Context, double Time, double& OutTime, FString& OutError)
		{
			if (!FMath::IsFinite(Time))
			{
				OutError = TEXT("Time must be a finite number of seconds");
				return false;
			}

			OutTime = Time < 0. ? Context.Debugger->GetScrubTime() : Time;
			return true;
		}

		void MoveCursor(IRewindDebugger& Debugger, double Time)
		{
			const double Duration = Debugger.GetRecordingDuration();
			const double Clamped = Duration > 0. ? FMath::Clamp(Time, 0., Duration) : FMath::Max(Time, 0.);
			Debugger.SetScrubTime(Clamped);
			Debugger.CenterViewOnTime(Clamped);
		}

		bool RequirePositiveId(int64 Id, const TCHAR* What, FString& OutError)
		{
			if (Id <= 0)
			{
				OutError = FString::Printf(TEXT("%s must name a recorded item; 0 is not an id"), What);
				return false;
			}

			return true;
		}

		/** Where a selection points: the navmesh and tile at the cursor time, and the tile's polygons when it has current ones. */
		struct FItemTarget
		{
			uint64 NavmeshId = 0;
			FNavigationTileKey Tile;
			FNavigationCursorState State;
			const FNavigationCursorMesh* Mesh = nullptr;
			const FNavigationTilePolygons* Polygons = nullptr;
		};

		/** Moves the cursor when Time is not negative, selects the navmesh and finds the tile in the state at the cursor time. */
		bool ResolveItemTarget(FContext& Context, double Time, int64 NavmeshId, int32 TileX, int32 TileY, int32 TileLayer,
			FItemTarget& OutTarget, FString& OutError)
		{
			if (!FMath::IsFinite(Time))
			{
				OutError = TEXT("Time must be a finite number of seconds");
				return false;
			}
			if (!ResolveNavmeshId(*Context.Model, NavmeshId, OutTarget.NavmeshId, OutError))
			{
				return false;
			}
			if (Time >= 0.)
			{
				MoveCursor(*Context.Debugger, Time);
			}

			PickMesh(*Context.Model, ::RewindDebugger::FObjectId(OutTarget.NavmeshId));
			OutTarget.Tile = FNavigationTileKey{TileX, TileY, TileLayer};
			const double CursorTime = Context.Debugger->GetScrubTime();
			Context.Model->StateModel.ReadAt(CursorTime, GetDefault<UNavigationRewindSettings>()->KeyframeInterval, OutTarget.State);
			OutTarget.Mesh = OutTarget.State.Meshes.Find(OutTarget.NavmeshId);
			const FNavigationCursorTile* const Tile = OutTarget.Mesh ? OutTarget.Mesh->Tiles.Find(OutTarget.Tile) : nullptr;
			if (!Tile)
			{
				OutError = FString::Printf(TEXT("Navmesh %lld has no tile (%d, %d, %d) at time %.3f"), static_cast<int64>(OutTarget.NavmeshId),
					TileX, TileY, TileLayer, CursorTime);
				return false;
			}

			if (Tile->HasCurrentPolygons() && OutTarget.Mesh->IsTileGeometryVisible(OutTarget.Tile))
			{
				OutTarget.Polygons = Tile->Polygons.Get();
			}

			return true;
		}

		/** Pins the hit in the viewport card, as a click does. Fails while the viewport cannot show the card yet. */
		bool PinHit(FContext& Context, const FNavigationHoverHit& Hit, FString& OutError)
		{
			SNavigationViewportOverlay* const Overlay = Context.Host->PrepareOverlay(Context.Debugger);
			if (!Overlay)
			{
				OutError = TEXT("The viewport card is not ready; it needs a visible level viewport. Call again after the next frame");
				return false;
			}

			Overlay->SelectItem(Hit);
			return true;
		}

		bool GetTargetKind(ENavigationInsightsPathfindItemKind Kind, ENavigationPathfindingTargetKind& OutKind)
		{
			using EKind = ENavigationPathfindingTargetKind;
			switch (Kind)
			{
			case ENavigationInsightsPathfindItemKind::Query: OutKind = EKind::Query; return true;
			case ENavigationInsightsPathfindItemKind::Point: OutKind = EKind::Point; return true;
			case ENavigationInsightsPathfindItemKind::Segment: OutKind = EKind::Segment; return true;
			case ENavigationInsightsPathfindItemKind::Polygon: OutKind = EKind::Polygon; return true;
			case ENavigationInsightsPathfindItemKind::Link: OutKind = EKind::Link; return true;
			case ENavigationInsightsPathfindItemKind::RequestedStart: OutKind = EKind::RequestedStart; return true;
			case ENavigationInsightsPathfindItemKind::RequestedEnd: OutKind = EKind::RequestedEnd; return true;
			case ENavigationInsightsPathfindItemKind::ProjectedStart: OutKind = EKind::ProjectedStart; return true;
			case ENavigationInsightsPathfindItemKind::ProjectedEnd: OutKind = EKind::ProjectedEnd; return true;
			case ENavigationInsightsPathfindItemKind::StartExtent: OutKind = EKind::StartExtent; return true;
			case ENavigationInsightsPathfindItemKind::EndExtent: OutKind = EKind::EndExtent; return true;
			case ENavigationInsightsPathfindItemKind::DestinationGap: OutKind = EKind::DestinationGap; return true;
			default: return false;
			}
		}
	}
}

using namespace UE::Navigation::Rewind::Api;

FNavigationInsightsRecordingStatus UNavigationInsightsLibrary::GetRecordingStatus()
{
	FString Error;
	FContext Context;
	if (!GetDebugger(Context, Error))
	{
		return Fail<FNavigationInsightsRecordingStatus>(Error);
	}

	FNavigationInsightsRecordingStatus Status;
	IRewindDebugger& Debugger = *Context.Debugger;
	const FNavigationPolygonControlStatus Polygons = FNavigationRecordingControl::GetStatus();
	Status.PolygonRecordingState = static_cast<ENavigationInsightsPolygonRecordingState>(static_cast<uint8>(Polygons.State));
	Status.bPolygonRecordingRequested = Polygons.bDesiredEnabled;
	Status.bPolygonRecordingConfirmedOn = Polygons.bConfirmed && Polygons.bEnabled;
	Status.bPolygonRecordingPending = Polygons.bPending;
	const TraceServices::IAnalysisSession* const Session = Debugger.GetAnalysisSession();
	Status.bHasSession = Session != nullptr;
	if (Session)
	{
		Context.Host->RefreshModel(&Debugger);
		BuildRecordingCounts(Context.Host->GetModel(), Status);
	}

	return Status;
}

void UNavigationInsightsLibrary::SetPolygonRecording(bool bEnabled)
{
	FString Error;
	FContext Context;
	if (!GetDebugger(Context, Error))
	{
		return Fail<void>(Error);
	}
	if (!FNavigationRecordingControl::SetPolygonsEnabled(bEnabled))
	{
		return Fail<void>(TEXT("The polygon recording request was not accepted; read the polygon state from GetRecordingStatus"));
	}
}

void UNavigationInsightsLibrary::SetViewsOpen(bool bOpen)
{
	INavigationInsightsHost* const Host = GetHost();
	if (!Host)
	{
		return Fail<void>(TEXT("The Navigation Insights module is not running"));
	}

	if (bOpen)
	{
		Host->OpenViews();
	}
	else
	{
		Host->CloseViews();
	}
}

TArray<FNavigationInsightsNavmesh> UNavigationInsightsLibrary::GetNavmeshes(double Time, int32 MaxCount)
{
	FString Error;
	FContext Context;
	double ReadTime = 0.;
	if (!GetSessionContext(Context, Error) || !ResolveTime(Context, Time, ReadTime, Error))
	{
		return Fail<TArray<FNavigationInsightsNavmesh>>(Error);
	}

	TArray<FNavigationInsightsNavmesh> Navmeshes;
	BuildNavmeshes(*Context.Model, ReadTime, MaxCount, Navmeshes);
	return Navmeshes;
}

FNavigationInsightsBuildProgress UNavigationInsightsLibrary::GetBuildProgress(double Time, int64 NavmeshId)
{
	FString Error;
	FContext Context;
	double ReadTime = 0.;
	FNavigationInsightsBuildProgress Progress;
	if (!GetSessionContext(Context, Error) || !ResolveTime(Context, Time, ReadTime, Error)
		|| !BuildBuildProgress(*Context.Model, ReadTime, NavmeshId, Progress, Error))
	{
		return Fail<FNavigationInsightsBuildProgress>(Error);
	}

	return Progress;
}

FNavigationInsightsTileList UNavigationInsightsLibrary::GetTiles(double Time, int64 NavmeshId, ENavigationInsightsTileFilter Filter, bool bFilterByBounds,
	const FBox& Bounds, int32 MaxCount)
{
	FString Error;
	FContext Context;
	double ReadTime = 0.;
	FNavigationInsightsTileList Tiles;
	if (!GetSessionContext(Context, Error) || !ResolveTime(Context, Time, ReadTime, Error)
		|| !BuildTiles(*Context.Model, ReadTime, NavmeshId, Filter, bFilterByBounds, Bounds, MaxCount, Tiles, Error))
	{
		return Fail<FNavigationInsightsTileList>(Error);
	}

	return Tiles;
}

FNavigationInsightsTilePolygons UNavigationInsightsLibrary::GetTilePolygons(double Time, int64 NavmeshId, int32 TileX, int32 TileY, int32 TileLayer,
	int32 MaxPolygons)
{
	FString Error;
	FContext Context;
	double ReadTime = 0.;
	FNavigationInsightsTilePolygons Polygons;
	if (!GetSessionContext(Context, Error) || !ResolveTime(Context, Time, ReadTime, Error)
		|| !BuildTilePolygons(*Context.Model, ReadTime, NavmeshId, TileX, TileY, TileLayer, MaxPolygons, Polygons, Error))
	{
		return Fail<FNavigationInsightsTilePolygons>(Error);
	}

	return Polygons;
}

FNavigationInsightsPolygon UNavigationInsightsLibrary::FindPolygonAt(double Time, int64 NavmeshId, const FVector& Location)
{
	FString Error;
	FContext Context;
	double ReadTime = 0.;
	FNavigationInsightsPolygon Polygon;
	if (!GetSessionContext(Context, Error) || !ResolveTime(Context, Time, ReadTime, Error)
		|| !BuildPolygonAt(*Context.Model, ReadTime, NavmeshId, Location, Polygon, Error))
	{
		return Fail<FNavigationInsightsPolygon>(Error);
	}

	return Polygon;
}

FNavigationInsightsDirtyRequestList UNavigationInsightsLibrary::GetDirtyRequests(double Time, int64 NavmeshId, bool bUnfinishedOnly, int32 MaxCount)
{
	FString Error;
	FContext Context;
	double ReadTime = 0.;
	FNavigationInsightsDirtyRequestList Requests;
	if (!GetSessionContext(Context, Error) || !ResolveTime(Context, Time, ReadTime, Error)
		|| !BuildDirtyRequests(*Context.Model, ReadTime, NavmeshId, bUnfinishedOnly, MaxCount, Requests, Error))
	{
		return Fail<FNavigationInsightsDirtyRequestList>(Error);
	}

	return Requests;
}

FNavigationInsightsIssueList UNavigationInsightsLibrary::GetIssues(double Time, int64 NavmeshId, int32 MaxCount)
{
	FString Error;
	FContext Context;
	double ReadTime = 0.;
	FNavigationInsightsIssueList Issues;
	if (!GetSessionContext(Context, Error) || !ResolveTime(Context, Time, ReadTime, Error)
		|| !BuildIssues(*Context.Model, ReadTime, NavmeshId, MaxCount, Issues, Error))
	{
		return Fail<FNavigationInsightsIssueList>(Error);
	}

	return Issues;
}

FNavigationInsightsPathfindList UNavigationInsightsLibrary::GetPathfinds(int64 NavmeshId, int64 WorldId, double BeginTime, double EndTime,
	ENavigationInsightsPathfindFilter Filter, int32 StartIndex, int32 MaxCount)
{
	FString Error;
	FContext Context;
	FNavigationInsightsPathfindList Pathfinds;
	if (!GetSessionContext(Context, Error)
		|| !BuildPathfinds(*Context.Model, NavmeshId, WorldId, BeginTime, EndTime, Filter, StartIndex, MaxCount, Pathfinds, Error))
	{
		return Fail<FNavigationInsightsPathfindList>(Error);
	}

	return Pathfinds;
}

FNavigationInsightsPathfindDetails UNavigationInsightsLibrary::GetPathfindDetails(int64 PathfindId, int32 MaxPoints, int32 MaxCorridor)
{
	FString Error;
	FContext Context;
	FNavigationInsightsPathfindDetails Details;
	if (!GetSessionContext(Context, Error) || !BuildPathfindDetails(*Context.Model, PathfindId, MaxPoints, MaxCorridor, Details, Error))
	{
		return Fail<FNavigationInsightsPathfindDetails>(Error);
	}

	return Details;
}

FNavigationInsightsItemExplanation UNavigationInsightsLibrary::ExplainPathfindItem(int64 PathfindId, int64 ItemId, bool bIsLink)
{
	FString Error;
	FContext Context;
	FNavigationInsightsItemExplanation Explanation;
	if (!GetSessionContext(Context, Error) || !BuildItemExplanation(*Context.Model, PathfindId, ItemId, bIsLink, Explanation, Error))
	{
		return Fail<FNavigationInsightsItemExplanation>(Error);
	}

	return Explanation;
}

TArray<FNavigationInsightsPathTileCoverage> UNavigationInsightsLibrary::GetPathTileCoverage(int32 MaxPathfinds)
{
	FString Error;
	FContext Context;
	if (!GetSessionContext(Context, Error))
	{
		return Fail<TArray<FNavigationInsightsPathTileCoverage>>(Error);
	}

	TArray<FNavigationInsightsPathTileCoverage> Coverage;
	BuildPathTileCoverage(*Context.Model, MaxPathfinds, Coverage);
	return Coverage;
}

FNavigationInsightsSelection UNavigationInsightsLibrary::GetSelection()
{
	FString Error;
	FContext Context;
	if (!GetSessionContext(Context, Error))
	{
		return Fail<FNavigationInsightsSelection>(Error);
	}

	FNavigationInsightsSelection Selection;
	BuildSelection(*Context.Model, Selection);
	return Selection;
}

void UNavigationInsightsLibrary::SelectNavmesh(int64 NavmeshId)
{
	FString Error;
	FContext Context;
	uint64 ResolvedId = 0;
	if (!GetSessionContext(Context, Error) || !RequirePositiveId(NavmeshId, TEXT("NavmeshId"), Error)
		|| !ResolveNavmeshId(*Context.Model, NavmeshId, ResolvedId, Error))
	{
		return Fail<void>(Error);
	}

	UE::Navigation::Rewind::PickMesh(*Context.Model, RewindDebugger::FObjectId(ResolvedId));
}

void UNavigationInsightsLibrary::SelectPolygon(double Time, int64 NavmeshId, int32 TileX, int32 TileY, int32 TileLayer, int32 PolygonIndex)
{
	FString Error;
	FContext Context;
	FItemTarget Target;
	if (!GetSessionContext(Context, Error) || !ResolveItemTarget(Context, Time, NavmeshId, TileX, TileY, TileLayer, Target, Error))
	{
		return Fail<void>(Error);
	}
	if (!Target.Polygons || !Target.Polygons->Areas.IsValidIndex(PolygonIndex))
	{
		return Fail<void>(FString::Printf(TEXT("Tile (%d, %d, %d) has no polygon %d at the cursor time"), TileX, TileY, TileLayer, PolygonIndex));
	}

	FNavigationHoverHit Hit;
	Hit.NavDataId = Target.NavmeshId;
	Hit.Tile = Target.Tile;
	Hit.PolygonIndex = PolygonIndex;
	if (!PinHit(Context, Hit, Error))
	{
		return Fail<void>(Error);
	}
}

void UNavigationInsightsLibrary::SelectTile(double Time, int64 NavmeshId, int32 TileX, int32 TileY, int32 TileLayer)
{
	FString Error;
	FContext Context;
	FItemTarget Target;
	if (!GetSessionContext(Context, Error) || !ResolveItemTarget(Context, Time, NavmeshId, TileX, TileY, TileLayer, Target, Error))
	{
		return Fail<void>(Error);
	}

	FNavigationHoverHit Hit;
	Hit.NavDataId = Target.NavmeshId;
	Hit.Tile = Target.Tile;
	if (!PinHit(Context, Hit, Error))
	{
		return Fail<void>(Error);
	}
}

void UNavigationInsightsLibrary::SelectLink(double Time, int64 NavmeshId, int32 TileX, int32 TileY, int32 TileLayer, int32 LinkIndex)
{
	FString Error;
	FContext Context;
	FItemTarget Target;
	if (!GetSessionContext(Context, Error) || !ResolveItemTarget(Context, Time, NavmeshId, TileX, TileY, TileLayer, Target, Error))
	{
		return Fail<void>(Error);
	}
	if (!Target.Polygons || !Target.Polygons->Links.IsValidIndex(LinkIndex))
	{
		return Fail<void>(FString::Printf(TEXT("Tile (%d, %d, %d) has no link %d at the cursor time"), TileX, TileY, TileLayer, LinkIndex));
	}

	FNavigationHoverHit Hit;
	Hit.NavDataId = Target.NavmeshId;
	Hit.Tile = Target.Tile;
	Hit.LinkIndex = LinkIndex;
	if (!PinHit(Context, Hit, Error))
	{
		return Fail<void>(Error);
	}
}

void UNavigationInsightsLibrary::SelectPathfind(int64 PathfindId)
{
	FString Error;
	FContext Context;
	if (!GetSessionContext(Context, Error) || !RequirePositiveId(PathfindId, TEXT("PathfindId"), Error))
	{
		return Fail<void>(Error);
	}

	FNavigationPathfindingViewModel& View = Context.Model->GetPathfindingViewModel();
	if (!View.SelectQuery(View.MakeKey(static_cast<uint64>(PathfindId))))
	{
		return Fail<void>(FString::Printf(TEXT("No retained pathfind has id %lld"), PathfindId));
	}

	Context.Host->RequestViewportInspection(true);
}

void UNavigationInsightsLibrary::InspectPathfindItem(int64 PathfindId, ENavigationInsightsPathfindItemKind Kind, int64 ItemIdOrIndex, int32 CardTab)
{
	FString Error;
	FContext Context;
	if (!GetSessionContext(Context, Error) || !RequirePositiveId(PathfindId, TEXT("PathfindId"), Error))
	{
		return Fail<void>(Error);
	}

	ENavigationPathfindingTargetKind TargetKind = ENavigationPathfindingTargetKind::Query;
	if (!GetTargetKind(Kind, TargetKind))
	{
		return Fail<void>(TEXT("Unknown pathfind item kind"));
	}
	if (CardTab < 0 || CardTab >= CardTabCount)
	{
		return Fail<void>(FString::Printf(TEXT("CardTab must be from 0 to %d"), CardTabCount - 1));
	}

	FNavigationPathfindingViewModel& View = Context.Model->GetPathfindingViewModel();
	const FNavigationPathfindingQueryKey Key = View.MakeKey(static_cast<uint64>(PathfindId));
	if (!View.SelectQuery(Key, false))
	{
		return Fail<void>(FString::Printf(TEXT("No retained pathfind has id %lld"), PathfindId));
	}

	using EKind = ENavigationPathfindingTargetKind;
	const bool bIndexedItem = TargetKind == EKind::Point || TargetKind == EKind::Segment;
	const int32 ItemIndex = bIndexedItem ? static_cast<int32>(ItemIdOrIndex) : INDEX_NONE;
	uint64 ReferenceId = bIndexedItem ? 0 : static_cast<uint64>(ItemIdOrIndex);
	const FNavigationPathfindingViewModel::FQueryPtr Query = View.FindQuery(Key);
	UE::Navigation::FPathfindingPoint Point;
	if (TargetKind == EKind::Point && Query && UE::Navigation::ReadPathfindingPoint(*Query, ItemIndex, Point))
	{
		ReferenceId = Point.Polygon;
	}

	if (!Context.Host->PrepareOverlay(Context.Debugger))
	{
		return Fail<void>(TEXT("The viewport card is not ready; it needs a visible level viewport. Call again after the next frame"));
	}

	const FNavigationPathfindingTarget Target{Key, TargetKind, ReferenceId, ItemIndex};
	if (!Context.Host->InspectPathfindItem(Target, CardTab))
	{
		return Fail<void>(TEXT("The viewport card is not ready; call again after the next frame"));
	}
}

void UNavigationInsightsLibrary::ClearSelection(bool bClearNavmesh)
{
	FString Error;
	FContext Context;
	if (!GetSessionContext(Context, Error))
	{
		return Fail<void>(Error);
	}

	Context.Model->GetPathfindingViewModel().ClearSelectedQuery();
	if (Context.Model->bHoverPinned)
	{
		if (SNavigationViewportOverlay* const Overlay = Context.Host->PrepareOverlay(Context.Debugger))
		{
			Overlay->ClearSelectedItem();
		}
	}

	Context.Host->RequestViewportInspection(false);
	if (bClearNavmesh)
	{
		Context.Model->SelectMesh(RewindDebugger::FObjectId());
	}
}

bool UNavigationInsightsLibrary::IsToolsetHidden_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const
{
	return Provider->IsRestricted();
}
