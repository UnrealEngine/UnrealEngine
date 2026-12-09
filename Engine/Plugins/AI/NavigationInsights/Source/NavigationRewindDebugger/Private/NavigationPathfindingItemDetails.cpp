// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationPathfindingViewModel.h"

#include "Internationalization/Text.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Char.h"
#include "Misc/PackageName.h"
#include "NavMesh/RecastNavMesh.h"
#include "NavigationEventReadModel.h"
#include "NavigationPathfindingDrawData.h"
#include "NavigationPathfindingPresentation.h"
#include "NavigationStateModel.h"

#include <cfloat>

#define LOCTEXT_NAMESPACE "NavigationPathfindingItemDetails"

FText FNavigationPathfindingPolygonRow::GetDescription() const
{
	const FString AreaName = Area.ToString();
	FString Description = AreaName.IsNumeric() ? FString::Printf(TEXT("Area %s"), *AreaName) :
		FString::Printf(TEXT("%s area"), *AreaName);
	for (const FString& FlagName : FlagNames)
	{
		FString Lowered = FlagName;
		if (!Lowered.IsEmpty())
		{
			Lowered[0] = FChar::ToLower(Lowered[0]);
		}

		Description += TEXT(", ") + Lowered;
	}

	return FText::FromString(Description);
}

namespace
{
	FText GetFilterFlagsText(uint32 Flags)
	{
		TArray<FString> Names;
		for (uint32 Index = 0; Index < 16; ++Index)
		{
			if ((Flags & (uint32(1) << Index)) != 0)
			{
				Names.Add(FText::Format(LOCTEXT("FilterFlag", "flag {0}"), FText::AsNumber(Index)).ToString());
			}
		}

		return Names.IsEmpty() ? LOCTEXT("NoFlags", "none") : FText::FromString(FString::Join(Names, TEXT(", ")));
	}

	struct FRouteAreaInterval
	{
		double Begin = 0.;
		double End = 1.;
		double HeightDifference = 0.;
		uint64 Polygon = 0;
	};

	bool ClipRouteTriangle(const FVector& Start, const FVector& End,
		const FNavigationPathfindingDrawTriangle& Triangle, FRouteAreaInterval& OutInterval)
	{
		const FVector Vertices[] = {Triangle.A, Triangle.B, Triangle.C};
		const FVector Normal = FVector::CrossProduct(Triangle.B - Triangle.A, Triangle.C - Triangle.A);
		if (FMath::Abs(Normal.Z) < UE_DOUBLE_SMALL_NUMBER)
		{
			return false;
		}

		const double Orientation = Normal.Z > 0. ? 1. : -1.;
		for (int32 EdgeIndex = 0; EdgeIndex < 3; ++EdgeIndex)
		{
			const FVector& Vertex = Vertices[EdgeIndex];
			const FVector Edge = Vertices[(EdgeIndex + 1) % 3] - Vertex;
			const double From = Orientation * (Edge.X * (Start.Y - Vertex.Y) - Edge.Y * (Start.X - Vertex.X));
			const double To = Orientation * (Edge.X * (End.Y - Vertex.Y) - Edge.Y * (End.X - Vertex.X));
			if (From < 0. && To < 0.)
			{
				return false;
			}

			if ((From < 0.) != (To < 0.))
			{
				const double Crossing = From / (From - To);
				if (From < 0.)
				{
					OutInterval.Begin = FMath::Max(OutInterval.Begin, Crossing);
				}
				else
				{
					OutInterval.End = FMath::Min(OutInterval.End, Crossing);
				}
			}
		}

		const FVector Midpoint = FMath::Lerp(Start, End, (OutInterval.Begin + OutInterval.End) * 0.5);
		OutInterval.HeightDifference = FMath::Abs(FVector::DotProduct(Midpoint - Triangle.A, Normal) / Normal.Z);
		OutInterval.Polygon = Triangle.Target.ItemId;
		return OutInterval.End > OutInterval.Begin;
	}
}

FText FNavigationPathfindingViewModel::GetCostLimitText(double CostLimit)
{
	return CostLimit >= static_cast<double>(FLT_MAX) ?
		LOCTEXT("UnlimitedCost", "No cost limit") : UE::Navigation::Rewind::GetPathfindingCostText(CostLimit);
}

FText FNavigationPathfindingViewModel::GetFlagsText(uint32 Flags)
{
	return FText::FromString(FString::Printf(TEXT("0x%X"), Flags));
}

FNavigationPathfindingItemDetails FNavigationPathfindingViewModel::ReadItemDetails(
	const FNavigationPathfindingTarget& Target)
{
	using EKind = ENavigationPathfindingTargetKind;
	using ESection = ENavigationPathfindingDetailSection;
	using namespace UE::Navigation::Rewind;
	FNavigationPathfindingItemDetails Details;
	const FQueryPtr Query = FindQuery(Target.Query);
	const FText Unknown = LOCTEXT("Unknown", "Not recorded");
	const FText NotRecorded = LOCTEXT("NotRecorded", "Not recorded");
	const auto AddRow = [&Details](ESection Section, const FText& Label, const FText& Value)
	{
		FNavigationPathfindingDetailRow& Row = Details.Rows.AddDefaulted_GetRef();
		Row.Section = Section;
		Row.Label = Label;
		Row.Value = Value;
	};
	if (!Query)
	{
		AddRow(ESection::Item, LOCTEXT("Pathfind", "Pathfind"),
			LOCTEXT("MissingQuery", "Pathfind no longer retained."));
		return Details;
	}

	TArray<UE::Navigation::FPathfindingPoint> UnpackedPoints;
	const TConstArrayView<UE::Navigation::FPathfindingPoint> QueryPoints = Query->IsPointsPacked()
		? (UE::Navigation::UnpackPathfindingPoints(*Query, UnpackedPoints), TConstArrayView<UE::Navigation::FPathfindingPoint>(UnpackedPoints))
		: TConstArrayView<UE::Navigation::FPathfindingPoint>(Query->Points);

	const auto AddEndpoint = [&Details, QueryPoints, Target](
		ESection Section, const FText& Label, const FVector& Position, EKind Kind, int32 Index,
		const FVector& Requested)
	{
		FNavigationPathfindingDetailRow& Row = Details.Rows.AddDefaulted_GetRef();
		Row.Section = Section;
		Row.Label = Label;
		Row.Value = GetPathfindingPositionText(Position);
		Row.ToolTip = GetPathfindingPositionText(Position);
		const bool bCompareEndpoint = Kind == EKind::Point ||
			(Target.Kind == EKind::Point && (Kind == EKind::RequestedStart || Kind == EKind::RequestedEnd));
		if (bCompareEndpoint && Position == Requested)
		{
			Row.Value = LOCTEXT("SamePosition", "Same position");
		}
		else if (bCompareEndpoint && FVector::DistSquared(Position, Requested) <=
			FMath::Square(PathfindingMarkerTolerance))
		{
			Row.Value = LOCTEXT("WithinTolerance", "Within 1 cm");
		}
		Row.Target = {Target.Query, Kind, 0, Index};
		if (Kind == EKind::Point && QueryPoints.IsValidIndex(Index))
		{
			Row.Target.ItemId = QueryPoints[Index].Polygon;
		}

		Row.Bounds = FBox(Position - FVector(50.), Position + FVector(50.));
		Row.bSelect = Row.Target != Target;
	};
	TOptional<FNavigationPathfindingItemContext> ItemContext;
	const auto AddPolygon = [this, &Details, &Query, &ItemContext, Target](uint64 ItemId, bool bLink)
	{
		if (!ItemContext.IsSet())
		{
			Model.BuildPathfindingItemContext(Query->Id, ItemContext.Emplace());
		}
		const FText Unknown = LOCTEXT("UnknownPolygon", "Unknown");
		const FNavigationPathfindingItemExplanation Facts = Model.ExplainPathfindingItem(
			Query->Id, ItemId, bLink ? ENavigationPathfindingItemKind::Link : ENavigationPathfindingItemKind::Polygon,
			bLink && Target.Kind == EKind::Link ? Target.Index : INDEX_NONE, &ItemContext.GetValue(),
			bLink && Target.Kind == EKind::Link ? &Target : nullptr);
		FNavigationPathfindingPolygonRow& Row = Details.Polygons.AddDefaulted_GetRef();
		Row.Target = {Target.Query, bLink ? EKind::Link : EKind::Polygon, ItemId,
			bLink && Target.Kind == EKind::Link ? Target.Index : INDEX_NONE};
		if (bLink && Target.Kind == EKind::Link)
		{
			Row.Target.LinkInstance = Target.LinkInstance;
		}
		Row.Id = GetIdText(ItemId);
		Row.CorridorIndex = Facts.CorridorIndex == INDEX_NONE ? Unknown : FText::AsNumber(Facts.CorridorIndex);
		Row.Area = Facts.Area.IsSet() ? FText::AsNumber(Facts.Area.GetValue()) : Unknown;
		const FNavigationCursorMesh* const Mesh = ItemContext->State.Meshes.Find(ResolveNavmesh(*Query));
		const FString* const AreaName = Mesh && Facts.Area.IsSet() ? Mesh->AreaClasses.Find(Facts.Area.GetValue()) : nullptr;
		if (AreaName)
		{
			Row.AreaToolTip = FText::FromString(*AreaName);
			FString DisplayName = FPackageName::ObjectPathToObjectName(*AreaName);
			DisplayName.RemoveFromStart(TEXT("NavArea_"));
			Row.Area = FText::FromString(DisplayName.Replace(TEXT("_"), TEXT(" ")));
		}

		Row.TravelCost = Facts.AreaCost.IsSet() ? GetPathfindingCostText(Facts.AreaCost.GetValue()) : Unknown;
		Row.EnteringCost = Facts.EnteringCost.IsSet() ? GetPathfindingCostText(Facts.EnteringCost.GetValue()) : Unknown;
		TArray<FString> Flags;
		if (Facts.bCorridorMembershipKnown && !Facts.bInCorridor)
		{
			Flags.Add(LOCTEXT("Outside", "Outside corridor").ToString());
		}

		if (Facts.ExcludedByFilter.IsSet() && Facts.ExcludedByFilter.GetValue())
		{
			Flags.Add(LOCTEXT("Excluded", "Excluded by filter").ToString());
		}

		if (Facts.EnteredThroughLink.IsSet() && Facts.EnteredThroughLink.GetValue())
		{
			Flags.Add(LOCTEXT("ViaLink", "Entered via nav link").ToString());
		}

		Row.FlagNames = Flags;
		Row.Flags = FText::FromString(FString::Join(Flags, TEXT(", ")));
	};

	if (Target.Kind == EKind::Query)
	{
		const FText Yes = LOCTEXT("Yes", "Yes");
		const FText No = LOCTEXT("No", "No");
		const bool bHasEngineQuery = Query->Kind != UE::Navigation::EPathfindingRecordKind::RejectedAttempt;
		const TSharedPtr<const UE::Navigation::FPathfindingFilterSnapshot, ESPMode::ThreadSafe>* const RecordedFilter =
			Model.PathfindingFilters.Find(Query->FilterId);
		const UE::Navigation::FPathfindingFilterSnapshot* const Filter =
			RecordedFilter && *RecordedFilter ? RecordedFilter->Get() : nullptr;
		if (bHasEngineQuery && Query->CostLimit < static_cast<double>(FLT_MAX))
		{
			AddRow(ESection::EngineRequest, LOCTEXT("CostLimit", "Cost limit"), GetCostLimitText(Query->CostLimit));
		}

		if (bHasEngineQuery && Filter && (Filter->IncludeFlags != 0xFFFF || Filter->ExcludeFlags != 0))
		{
			const FText Include = Filter->IncludeFlags == 0xFFFF ? LOCTEXT("AllFlags", "all") : GetFilterFlagsText(Filter->IncludeFlags);
			const FText Exclude = GetFilterFlagsText(Filter->ExcludeFlags);
			AddRow(ESection::EngineRequest, LOCTEXT("Filter", "Filter"),
				FText::Format(LOCTEXT("FilterFlags", "Include: {0}, Exclude: {1}"), Include, Exclude));
		}

		AddRow(ESection::EngineRequest, LOCTEXT("AgentRadius", "Agent radius"),
			bHasEngineQuery ? FText::Format(LOCTEXT("Centimeters", "{0} cm"), FText::AsNumber(Query->AgentRadius)) : NotRecorded);
		AddRow(ESection::EngineRequest, LOCTEXT("AgentHeight", "Agent height"),
			bHasEngineQuery ? FText::Format(LOCTEXT("Centimeters", "{0} cm"), FText::AsNumber(Query->AgentHeight)) : NotRecorded);
		AddRow(ESection::Request, LOCTEXT("AllowPartial", "Allow partial"),
			bHasEngineQuery ? Query->bAllowPartial ? Yes : No : NotRecorded);
		AddRow(ESection::EngineRequest, LOCTEXT("NavigableEnd", "Require navigable end"),
			bHasEngineQuery ? Query->bRequireNavigableEnd ? Yes : No : NotRecorded);
		AddRow(ESection::EnginePath, LOCTEXT("PathId", "Path id"), Query->PathId ? GetIdText(Query->PathId) : NotRecorded);
		AddRow(ESection::EnginePath, LOCTEXT("Revision", "Revision"), bHasEngineQuery ? GetIdText(Query->Revision) : NotRecorded);
		const bool bHasSearchDiagnostics = Query->Diagnostics.Stage == ENavigationPathfindingStage::Search ||
			Query->Diagnostics.Stage == ENavigationPathfindingStage::Complete;
		AddRow(ESection::Path, LOCTEXT("NodesUsed", "Nodes used"),
			bHasSearchDiagnostics && Query->Diagnostics.NodePoolCount > 0 ?
				Filter && Filter->MaxSearchNodes > 0 ? FText::Format(LOCTEXT("NodesOfBudget", "{0} of {1}"),
					FText::AsNumber(Query->Diagnostics.NodePoolCount), FText::AsNumber(Filter->MaxSearchNodes)) :
					FText::AsNumber(Query->Diagnostics.NodePoolCount) : NotRecorded);
		const FString& CallerResult = Query->GetCallerResultLabel();
		if (!CallerResult.IsEmpty())
		{
			AddRow(ESection::EnginePath, LOCTEXT("CallerResult", "Caller result"), FText::FromString(CallerResult));
		}
		AddRow(ESection::Path, LOCTEXT("Length", "Returned path length"),
			bHasEngineQuery ? GetPathfindingLengthText(Query->Length) : NotRecorded);
		if (QueryPoints.Num() > 1)
		{
			const double StraightLine = FVector::Distance(Query->Start, Query->End);
			if (!Query->bPartial && StraightLine > PathfindingMarkerTolerance)
			{
				FNumberFormattingOptions RatioOptions = FNumberFormattingOptions::DefaultNoGrouping();
				RatioOptions.MaximumFractionalDigits = 1;
				AddRow(ESection::Path, LOCTEXT("Detour", "Detour"),
					FText::Format(LOCTEXT("DetourLengths", "{0} path for {1} straight line ({2}x)"),
						GetPathfindingLengthText(Query->Length), GetPathfindingLengthText(StraightLine),
						FText::AsNumber(Query->Length / StraightLine, &RatioOptions)));
			}

			const TSharedRef<FNavigationPathfindingDrawData> Route = FNavigationPathfindingDrawData::Build(Model, Target.Query, 0.);
			FNavigationPathfindingItemContext Context;
			Model.BuildPathfindingItemContext(Query->Id, Context);
			TMap<uint64, FText> PolygonAreas;
			TMap<FString, double> AreaLengths;
			double NavLinkLength = 0.;
			for (int32 PointIndex = 0; PointIndex + 1 < QueryPoints.Num(); ++PointIndex)
			{
				const FVector Start = QueryPoints[PointIndex].Location;
				const FVector End = QueryPoints[PointIndex + 1].Location;
				const double Length = FVector::Distance(Start, End);
				// A link traversal is not on the ground below it, even when its XY span crosses corridor polygons.
				if (QueryPoints[PointIndex].Link || FNavMeshNodeFlags(QueryPoints[PointIndex].Flags).IsNavLink())
				{
					NavLinkLength += Length;
					continue;
				}

				TArray<FRouteAreaInterval> Intervals;
				TArray<double> Boundaries = {0., 1.};
				for (const FNavigationPathfindingDrawTriangle& Triangle : Route->Triangles)
				{
					FRouteAreaInterval Interval;
					if (Triangle.Target.Kind == ENavigationPathfindingTargetKind::Polygon
						&& ClipRouteTriangle(Start, End, Triangle, Interval))
					{
						Intervals.Add(Interval);
						Boundaries.Add(Interval.Begin);
						Boundaries.Add(Interval.End);
					}
				}

				Boundaries.Sort();
				for (int32 BoundaryIndex = 0; BoundaryIndex + 1 < Boundaries.Num(); ++BoundaryIndex)
				{
					const double Middle = (Boundaries[BoundaryIndex] + Boundaries[BoundaryIndex + 1]) * 0.5;
					const FRouteAreaInterval* Best = nullptr;
					for (const FRouteAreaInterval& Interval : Intervals)
					{
						if (Middle >= Interval.Begin && Middle <= Interval.End &&
							(!Best || Interval.HeightDifference < Best->HeightDifference))
						{
							Best = &Interval;
						}
					}

					FText Area = NotRecorded;
					if (Best)
					{
						FText* AreaName = PolygonAreas.Find(Best->Polygon);
						if (!AreaName)
						{
							const FNavigationPathfindingItemExplanation Facts = Model.ExplainPathfindingItem(
								Query->Id, Best->Polygon, ENavigationPathfindingItemKind::Polygon, INDEX_NONE, &Context);
							const FNavigationCursorMesh* const Mesh = Context.State.Meshes.Find(ResolveNavmesh(*Query));
							const FString* const Class = Mesh && Facts.Area.IsSet() ? Mesh->AreaClasses.Find(Facts.Area.GetValue()) : nullptr;
							FString Name = Class ? FPackageName::ObjectPathToObjectName(*Class)
								: Facts.Area.IsSet() ? FText::Format(LOCTEXT("RouteAreaId", "Area {0}"), FText::AsNumber(Facts.Area.GetValue())).ToString()
								: NotRecorded.ToString();
							Name.RemoveFromStart(TEXT("NavArea_"));
							AreaName = &PolygonAreas.Add(Best->Polygon, FText::FromString(Name.Replace(TEXT("_"), TEXT(" "))));
						}

						Area = *AreaName;
					}

					AreaLengths.FindOrAdd(Area.ToString()) += Length * (Boundaries[BoundaryIndex + 1] - Boundaries[BoundaryIndex]);
				}
			}

			AreaLengths.KeySort([](const FString& Left, const FString& Right)
			{
				return Left < Right;
			});
			TArray<FString> Areas;
			const FString NavLinkLabel = LOCTEXT("RouteNavLink", "Nav link").ToString();
			bool bAddedNavLink = NavLinkLength <= 0.;
			for (const TPair<FString, double>& Area : AreaLengths)
			{
				if (!bAddedNavLink && NavLinkLabel < Area.Key)
				{
					Areas.Add(FText::Format(LOCTEXT("RouteAreaLength", "{0} {1}"),
						FText::FromString(NavLinkLabel), GetPathfindingLengthText(NavLinkLength)).ToString());
					bAddedNavLink = true;
				}
				if (Area.Value > 0.)
				{
					Areas.Add(FText::Format(LOCTEXT("RouteAreaLength", "{0} {1}"),
						FText::FromString(Area.Key), GetPathfindingLengthText(Area.Value)).ToString());
				}
			}
			if (!bAddedNavLink)
			{
				Areas.Add(FText::Format(LOCTEXT("RouteAreaLength", "{0} {1}"),
					FText::FromString(NavLinkLabel), GetPathfindingLengthText(NavLinkLength)).ToString());
			}

			AddRow(ESection::Path, LOCTEXT("RouteAreas", "Route areas"),
				Areas.IsEmpty() ? NotRecorded : FText::FromString(FString::Join(Areas, TEXT(", "))));
			Details.Rows.Last().ToolTip = LOCTEXT("RouteAreasTip",
				"Distance along the returned path inside recorded corridor shapes. Uncovered sections are not recorded.");
		}
		AddRow(ESection::Path, LOCTEXT("Cost", "Path cost"),
			bHasEngineQuery ? GetPathfindingCostText(Query->Cost) : NotRecorded);
		Details.Rows.Last().ToolTip = LOCTEXT("PathCostUnits", "Path cost is distance in centimeters weighted by area travel costs, plus entering costs.");
		AddRow(ESection::Path, LOCTEXT("SolveTime", "Solve time"),
			bHasEngineQuery ? GetPathfindingDurationText(Query->DurationSeconds) : LOCTEXT("NoSolve", "No solve"));
		const FText Failure = GetFailureText(*Query);
		if (!Failure.IsEmpty())
		{
			AddRow(ESection::Path, LOCTEXT("Failure", "Cause"), Failure);
		}
	}
	else if (Target.Kind == EKind::Segment)
	{
		TArray<FNavigationPathfindingSegment> Segments;
		Model.BuildPathfindingSegments(Query->Id, Segments);
		if (!Segments.IsValidIndex(Target.Index))
		{
			AddRow(ESection::Item, LOCTEXT("Segment", "Segment"), LOCTEXT("MissingSegment", "Segment not recorded."));
			return Details;
		}

		const FNavigationPathfindingSegment& Segment = Segments[Target.Index];
		AddEndpoint(ESection::Item, LOCTEXT("SegmentStart", "From"), Segment.Start,
			EKind::Point, Segment.Index, Segment.Start);
		Details.Rows.Last().Value = GetPathfindingItemTitle(Details.Rows.Last().Target, QueryPoints.Num());
		AddEndpoint(ESection::Item, LOCTEXT("SegmentEnd", "To"), Segment.End,
			EKind::Point, Segment.Index + 1, Segment.End);
		Details.Rows.Last().Value = GetPathfindingItemTitle(Details.Rows.Last().Target, QueryPoints.Num());
		AddRow(ESection::Item, LOCTEXT("SegmentLength", "Length"), GetPathfindingLengthText(Segment.Length));
		AddRow(ESection::EngineItem, LOCTEXT("SegmentPosition", "Position"), GetPathfindingPositionText(Segment.Start));
		AddRow(ESection::Item, LOCTEXT("LegCost", "Path cost"),
			Segment.LegCost.IsSet() ? GetPathfindingCostText(Segment.LegCost.GetValue()) : Unknown);
		Details.Rows.Last().ToolTip = LOCTEXT("PathCostUnits", "Path cost is distance in centimeters weighted by area travel costs, plus entering costs.");
		if (Segment.LinkId || Segment.bIsNavLink)
		{
			FNavigationPathfindingDetailRow& LinkRow = Details.Rows.AddDefaulted_GetRef();
			LinkRow.Label = LOCTEXT("Link", "Nav link");
			LinkRow.Value = LOCTEXT("RecordedLink", "Recorded");
			const TSharedRef<FNavigationPathfindingDrawData> LinkData = FNavigationPathfindingDrawData::Build(Model, Target.Query, 0.);
			int32 LinkIndex = INDEX_NONE;
			int32 LinkMatches = 0;
			for (int32 Index = 0; Index < LinkData->Links.Num(); ++Index)
			{
				if (FNavigationPathfindingDrawData::IsLinkTraversal(LinkData->Links[Index],
					Segment.LinkId, Segment.Start, Segment.End))
				{
					LinkIndex = Index;
					++LinkMatches;
				}
			}
			if (LinkMatches != 1)
			{
				LinkIndex = INDEX_NONE;
			}

			if (LinkIndex == INDEX_NONE)
			{
				LinkRow.Value = LOCTEXT("LinkGeometryNotMatched", "Link geometry not matched");
			}

			if (!Segment.LinkId && LinkIndex == INDEX_NONE)
			{
				LinkRow.Label = LOCTEXT("UnknownLinkLabel", "Link");
				LinkRow.Value = LOCTEXT("UnknownLinkId", "Off-mesh link (id not recorded)");
			}

			LinkRow.Target = {Target.Query, EKind::Link, Segment.LinkId, LinkIndex};
			LinkRow.Target.TraversalPointIndex = Segment.Index;
			if (LinkData->Links.IsValidIndex(LinkIndex))
			{
				LinkRow.Target.SetLinkInstance(LinkData->Links[LinkIndex]);
			}
			LinkRow.Bounds = GetItemBounds(LinkRow.Target);
			LinkRow.bSelect = (Segment.LinkId || LinkIndex != INDEX_NONE) && LinkRow.Target != Target;
		}

		for (uint64 Polygon : Segment.CrossedPolygons)
		{
			AddPolygon(Polygon, false);
		}

		if (Segment.CrossedPolygons.IsEmpty())
		{
			AddRow(ESection::Item, LOCTEXT("CrossedPolygons", "Crossed polygons"), Unknown);
		}
	}
	else if (Target.Kind == EKind::Polygon || Target.Kind == EKind::Link)
	{
		AddPolygon(Target.ItemId, Target.Kind == EKind::Link);
		if (Target.Kind == EKind::Link)
		{
			const TSharedRef<FNavigationPathfindingDrawData> Data =
				FNavigationPathfindingDrawData::Build(Model, Target.Query, 0.);
			FNavigationCursorState LinkState;
			const FNavigationRecordedLink* Link = nullptr;
			if (Data->Links.IsValidIndex(Target.Index) && Target.MatchesLink(Data->Links[Target.Index]))
			{
				Link = &Data->Links[Target.Index];
			}

			if (!Link)
			{
				Model.StateModel.ReadAt(Query->RecordingTime, 1., LinkState);
				const FNavigationCursorMesh* const Mesh = LinkState.Meshes.Find(ResolveNavmesh(*Query));
				bool bAmbiguous = false;
				if (Mesh && !Mesh->bRemoved)
				{
					for (const TPair<FNavigationTileKey, FNavigationCursorTile>& Tile : Mesh->Tiles)
					{
						const FNavigationTilePolygons* const Polygons = Tile.Value.Polygons.Get();
						if (!Polygons || !Mesh->IsTileGeometryVisible(Tile.Key)
							|| Tile.Value.PolygonTime < Tile.Value.LastRebuilt || Tile.Value.State == ENavigationTileState::Removed)
						{
							continue;
						}
						for (const FNavigationRecordedLink& Candidate : Polygons->Links)
						{
							if (Target.MatchesLink(Candidate))
							{
								bAmbiguous |= Link != nullptr;
								Link = &Candidate;
							}
						}
					}
				}
				if (bAmbiguous)
				{
					Link = nullptr;
				}
			}

			AddRow(ESection::Item, LOCTEXT("Direction", "Recorded link direction"),
				Link ? Link->bBidirectional ? LOCTEXT("BothWays", "Both ways") :
					LOCTEXT("OneWay", "One way") : LOCTEXT("MissingDirection", "Link direction not recorded."));
			for (int32 PointIndex = 0; PointIndex + 1 < QueryPoints.Num(); ++PointIndex)
			{
				if (QueryPoints[PointIndex].Link != Target.ItemId
					|| (Target.TraversalPointIndex != INDEX_NONE && Target.TraversalPointIndex != PointIndex)
					|| (Link && !FNavigationPathfindingDrawData::IsLinkTraversal(*Link, Target.ItemId,
						QueryPoints[PointIndex].Location, QueryPoints[PointIndex + 1].Location))
					|| (!Target.ItemId && !FNavMeshNodeFlags(QueryPoints[PointIndex].Flags).IsNavLink()))
				{
					continue;
				}

				FNavigationPathfindingDetailRow& Segment = Details.Rows.AddDefaulted_GetRef();
				Segment.Label = LOCTEXT("TraversalSegment", "Recorded traversal");
				Segment.Target = {Target.Query, EKind::Segment, 0, PointIndex};
				Segment.Value = GetPathfindingItemTitle(Segment.Target, QueryPoints.Num());
				Segment.Bounds = FBox(ForceInit);
				Segment.Bounds += QueryPoints[PointIndex].Location;
				Segment.Bounds += QueryPoints[PointIndex + 1].Location;
				Segment.bSelect = true;
				if (Link && FNavigationPathfindingDrawData::IsLinkTraversal(*Link, Target.ItemId,
					QueryPoints[PointIndex].Location, QueryPoints[PointIndex + 1].Location))
				{
					bool bForward = false;
					FNavigationPathfindingDrawData::IsLinkTraversal(*Link, Target.ItemId,
						QueryPoints[PointIndex].Location, QueryPoints[PointIndex + 1].Location, &bForward);
					AddRow(ESection::Item, LOCTEXT("TraversalDirection", "Traversal direction"), bForward ?
						LOCTEXT("StartToEnd", "Start -> end") : LOCTEXT("EndToStart", "End -> start"));
				}
			}
		}
	}
	else if (Target.Kind == EKind::Point && QueryPoints.IsValidIndex(Target.Index))
	{
		const UE::Navigation::FPathfindingPoint& Point = QueryPoints[Target.Index];
		AddRow(ESection::Item, LOCTEXT("ReturnedPoint", "Position"), GetPathfindingPositionText(Point.Location));
		Details.Rows.Last().ToolTip = GetPathfindingPositionText(Point.Location);

		if (QueryPoints.Num() == 1)
		{
			AddEndpoint(ESection::Item, LOCTEXT("SingleRequestedEnd", "Requested destination"),
				Query->End, EKind::RequestedEnd, INDEX_NONE, Point.Location);
			AddRow(ESection::Item, LOCTEXT("SingleEndDifference", "Destination difference"),
				GetPathfindingLengthText(FVector::Distance(Point.Location, Query->End)));
		}
	}
	else if (Target.Kind == EKind::DestinationGap)
	{
		if (Query->bPartial && !QueryPoints.IsEmpty())
		{
			AddRow(ESection::Item, LOCTEXT("GapLength", "Straight-line gap"),
				GetPathfindingLengthText(FVector::Distance(QueryPoints.Last().Location, Query->End)));
			Details.Rows.Last().ToolTip = LOCTEXT("NotRoute", "Straight-line separation; not a traversable path segment.");
			AddEndpoint(ESection::EngineItem, LOCTEXT("GapFrom", "Returned end"), QueryPoints.Last().Location,
				EKind::Point, QueryPoints.Num() - 1, Query->End);
			AddEndpoint(ESection::EngineItem, LOCTEXT("GapTo", "Requested destination"), Query->End,
				EKind::RequestedEnd, INDEX_NONE, Query->End);

		}
	}
	else if (Target.Kind != EKind::Query)
	{
		const bool bStart = Target.Kind == EKind::StartExtent || Target.Kind == EKind::RequestedStart
			|| Target.Kind == EKind::ProjectedStart;
		const bool bProjected = Target.Kind == EKind::ProjectedStart || Target.Kind == EKind::ProjectedEnd;
		const FVector Position = bProjected ?
			bStart ? Query->Diagnostics.ProjectedStart : Query->Diagnostics.ProjectedEnd :
			bStart ? Query->Start : Query->End;
		const bool bProjectionRecorded = bStart ? Query->Diagnostics.bHasStartProjection :
			Query->Diagnostics.bHasEndProjection;
		if (bProjected && !bProjectionRecorded)
		{
			AddRow(ESection::Item, LOCTEXT("Projection", "Projection"), NotRecorded);
			return Details;
		}

		if (Target.Kind == EKind::RequestedStart || Target.Kind == EKind::RequestedEnd)
		{
			AddEndpoint(ESection::Item, LOCTEXT("Position", "Position"), Position,
				Target.Kind, INDEX_NONE, Position);
		}

		if (bProjected)
		{
			AddEndpoint(ESection::Item, LOCTEXT("ProjectedPoint", "Position"),
				Position, Target.Kind, INDEX_NONE, bStart ? Query->Start : Query->End);
			AddEndpoint(ESection::Item, bStart ? LOCTEXT("RequestedStart", "Requested start") :
				LOCTEXT("RequestedEnd", "Requested destination"), bStart ? Query->Start : Query->End,
				bStart ? EKind::RequestedStart : EKind::RequestedEnd, INDEX_NONE, Position);
			const double Difference = FVector::Distance(Position, bStart ? Query->Start : Query->End);
			if (Difference > 0.)
			{
				AddRow(ESection::Item, LOCTEXT("ProjectionDifference", "Projection offset"), GetPathfindingLengthText(Difference));
			}
		}

		if (Target.Kind == EKind::StartExtent || Target.Kind == EKind::EndExtent)
		{
			AddEndpoint(ESection::Item, LOCTEXT("ExtentCenter", "Center"), bStart ? Query->Start : Query->End,
				bStart ? EKind::RequestedStart : EKind::RequestedEnd, INDEX_NONE, Position);
			AddRow(ESection::Item, LOCTEXT("HalfExtents", "Projection half-extents"),
				Query->Kind == UE::Navigation::EPathfindingRecordKind::RejectedAttempt ||
				Query->Diagnostics.Stage == ENavigationPathfindingStage::Unknown ? NotRecorded :
					GetPathfindingPositionText(Query->Diagnostics.Extent));
		}
	}

	const bool bRequestedEndpoint = Target.Kind == EKind::RequestedStart || Target.Kind == EKind::RequestedEnd;
	const bool bReturnedEndpoint = Target.Kind == EKind::Point && QueryPoints.IsValidIndex(Target.Index) &&
		(Target.Index == 0 || Target.Index == QueryPoints.Num() - 1);
	if (bRequestedEndpoint || bReturnedEndpoint)
	{
		const bool bStart = Target.Kind == EKind::RequestedStart || (bReturnedEndpoint && Target.Index == 0);
		const FVector Requested = bStart ? Query->Start : Query->End;
		if (bReturnedEndpoint)
		{
			AddEndpoint(ESection::Item, bStart ? LOCTEXT("RequestedStart", "Requested start") :
				LOCTEXT("RequestedEnd", "Requested destination"), Requested,
				bStart ? EKind::RequestedStart : EKind::RequestedEnd, INDEX_NONE, QueryPoints[Target.Index].Location);
		}
		else if (!QueryPoints.IsEmpty())
		{
			const int32 Index = bStart ? 0 : QueryPoints.Num() - 1;
			AddEndpoint(ESection::Item, bStart ? LOCTEXT("ReturnedStart", "Returned start") :
				LOCTEXT("ReturnedEnd", "Returned end"), QueryPoints[Index].Location, EKind::Point, Index, Requested);
		}
		else
		{
			AddRow(ESection::Item, LOCTEXT("Returned", "Returned"), LOCTEXT("NoReturnedPath", "No returned path"));
		}

		if (!QueryPoints.IsEmpty())
		{
			const double Difference = FVector::Distance(Requested, QueryPoints[bStart ? 0 : QueryPoints.Num() - 1].Location);
			if (Difference > 0.)
			{
				AddRow(ESection::Item, bStart ? LOCTEXT("StartOffset", "Returned start offset") :
					LOCTEXT("EndOffset", "Returned end offset"), GetPathfindingLengthText(Difference));
			}
		}
	}

	if (Target.Kind == EKind::Query)
	{
		const ESection Section = Target.Kind == EKind::Query ? ESection::Endpoints : ESection::Item;
		AddEndpoint(Section, LOCTEXT("RequestedStart", "Requested start"),
			Query->Start, EKind::RequestedStart, INDEX_NONE, Query->Start);
		if (!QueryPoints.IsEmpty())
		{
			AddEndpoint(Section, LOCTEXT("ReturnedStart", "Returned start"),
				QueryPoints[0].Location, EKind::Point, 0, Query->Start);
		}
		else
		{
			AddRow(Section, LOCTEXT("ReturnedStart", "Returned start"), LOCTEXT("NoReturnedPath", "No returned path"));
		}

		AddEndpoint(Section, LOCTEXT("RequestedEnd", "Requested destination"),
			Query->End, EKind::RequestedEnd, INDEX_NONE, Query->End);
		if (!QueryPoints.IsEmpty())
		{
			AddEndpoint(Section, LOCTEXT("ReturnedEnd", "Returned end"),
				QueryPoints.Last().Location, EKind::Point, QueryPoints.Num() - 1, Query->End);
		}
		else
		{
			AddRow(Section, LOCTEXT("ReturnedEnd", "Returned end"), LOCTEXT("NoReturnedPath", "No returned path"));
		}
	}

	if (Target.Kind == EKind::Query && !QueryPoints.IsEmpty())
	{
		const double Difference = FVector::Distance(QueryPoints.Last().Location, Query->End);
		if (Difference > 0. && !(Query->bPartial && Difference > PathfindingMarkerTolerance))
		{
			AddRow(ESection::Endpoints, LOCTEXT("DestinationOffset", "Distance to requested destination"), GetPathfindingLengthText(Difference));
			Details.Rows.Last().ToolTip = LOCTEXT("DifferenceTip",
				"Straight-line distance between requested and returned positions; not remaining route length.");
		}

		if (Query->bPartial && Difference > PathfindingMarkerTolerance)
		{
			FNavigationPathfindingDetailRow& Gap = Details.Rows.AddDefaulted_GetRef();
			Gap.Section = ESection::Endpoints;
			Gap.Label = LOCTEXT("Gap", "Distance to requested destination");
			Gap.Value = GetPathfindingLengthText(Difference);
			Gap.Target = {Target.Query, EKind::DestinationGap};
			Gap.Bounds = FBox(QueryPoints.Last().Location, QueryPoints.Last().Location);
			Gap.Bounds += Query->End;
			Gap.bSelect = true;
			Gap.ToolTip = LOCTEXT("DifferenceTip",
				"Straight-line distance between requested and returned positions; not remaining route length.");
		}
	}

	if (Target.Kind == EKind::Query)
	{
		for (int32 PointIndex = 1; PointIndex + 1 < QueryPoints.Num(); ++PointIndex)
		{
			AddEndpoint(ESection::EnginePath,
				GetPathfindingItemTitle({Target.Query, EKind::Point, QueryPoints[PointIndex].Polygon, PointIndex}, QueryPoints.Num()),
				QueryPoints[PointIndex].Location, EKind::Point, PointIndex, QueryPoints[PointIndex].Location);
			Details.Rows.Last().Value = GetPathfindingPositionText(QueryPoints[PointIndex].Location);
		}

		if (Query->Kind == UE::Navigation::EPathfindingRecordKind::RejectedAttempt)
		{
			Details.Rows.RemoveAll([](const FNavigationPathfindingDetailRow& Row)
			{
				return Row.Section == ESection::Request || Row.Section == ESection::EngineRequest;
			});

		}

		if (Query->Diagnostics.bHasStartProjection)
		{
			AddEndpoint(ESection::Projections, LOCTEXT("ProjectedStart", "Projected start"),
				Query->Diagnostics.ProjectedStart, EKind::ProjectedStart, INDEX_NONE, Query->Start);
		}

		if (Query->Diagnostics.bHasEndProjection)
		{
			AddEndpoint(ESection::Projections, LOCTEXT("ProjectedEnd", "Projected destination"),
				Query->Diagnostics.ProjectedEnd, EKind::ProjectedEnd, INDEX_NONE, Query->End);
		}
	}

	return Details;
}

#undef LOCTEXT_NAMESPACE
