// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationPathfindingPresentation.h"

#include "Internationalization/Regex.h"
#include "Math/UnrealMathUtility.h"

#define LOCTEXT_NAMESPACE "NavigationPathfindingPresentation"

namespace UE::Navigation::Rewind
{
	FText GetPathfindingLengthText(double Centimeters)
	{
		FNumberFormattingOptions Options = FNumberFormattingOptions::DefaultNoGrouping();
		Options.MinimumFractionalDigits = 2;
		Options.MaximumFractionalDigits = 2;
		return Centimeters > 0. && Centimeters < 1. ? LOCTEXT("TinyLength", "<0.01 m") :
			FText::Format(LOCTEXT("Length", "{0} m"), FText::AsNumber(Centimeters / 100., &Options));
	}

	FText GetPathfindingDurationText(double Seconds)
	{
		FNumberFormattingOptions Options = FNumberFormattingOptions::DefaultNoGrouping();
		Options.MaximumFractionalDigits = 3;
		return Seconds > 0. && Seconds < 0.000001 ? LOCTEXT("TinyDuration", "<0.001 ms") :
			FText::Format(LOCTEXT("Duration", "{0} ms"), FText::AsNumber(Seconds * 1000., &Options));
	}

	FText GetPathfindingCostText(double Cost)
	{
		FNumberFormattingOptions Options = FNumberFormattingOptions::DefaultWithGrouping();
		Options.MinimumFractionalDigits = 2;
		Options.MaximumFractionalDigits = 2;

		return FText::AsNumber(Cost, &Options);
	}

	FText GetPathTileCoverageText(int32 CorridorPolygons, int32 CoveredPolygons, int32 DroppedPolygons, double MaxWaitSeconds)
	{
		if (CorridorPolygons <= 0 || CoveredPolygons >= CorridorPolygons)
		{
			return FText::GetEmpty();
		}

		const FText Recorded = FText::Format(LOCTEXT("PathTileCoverage", "{0} of {1} corridor polygons recorded"),
			FText::AsNumber(CoveredPolygons), FText::AsNumber(CorridorPolygons));
		if (DroppedPolygons <= 0)
		{
			return Recorded;
		}

		FNumberFormattingOptions Options = FNumberFormattingOptions::DefaultNoGrouping();
		Options.MaximumFractionalDigits = 1;
		return FText::Format(LOCTEXT("PathTileCoverageDropped",
			"{0}; {1} were dropped after waiting more than {2} s for a tile build"),
			Recorded, FText::AsNumber(DroppedPolygons), FText::AsNumber(MaxWaitSeconds, &Options));
	}

	FText GetPathfindingPositionText(const FVector& Position)
	{
		FNumberFormattingOptions Options = FNumberFormattingOptions::DefaultNoGrouping();
		Options.MinimumFractionalDigits = 1;
		Options.MaximumFractionalDigits = 1;
		return FText::Format(LOCTEXT("Position", "X {0}  Y {1}  Z {2} cm"),
			FText::AsNumber(Position.X, &Options), FText::AsNumber(Position.Y, &Options),
			FText::AsNumber(Position.Z, &Options));
	}

	FString GetReadablePathfindingOwnerName(const FString& Name)
	{
		// Only generated actor suffixes are removed: the session suffix and the globally unique actor id built in LevelActor.cpp.
		// Authored numeric suffixes remain intact.
		static const FRegexPattern GeneratedSuffix(TEXT("(_UAID_[0-9A-Fa-f]{18}(_[0-9]+)?|_[a-z0-9]{1,13}_[0-9]{10})$"));
		FRegexMatcher Matcher(GeneratedSuffix, Name);
		return Matcher.FindNext() ? Name.Left(Matcher.GetMatchBeginning()) : Name;
	}

	FText GetPathfindingItemTitle(const FNavigationPathfindingTarget& Target, int32 PointCount)
	{
		using EKind = ENavigationPathfindingTargetKind;
		switch (Target.Kind)
		{
			case EKind::Query:
				return FText::Format(LOCTEXT("Query", "Pathfind #{0}"),
					FText::AsNumber(Target.Query.QueryId, &FNumberFormattingOptions::DefaultNoGrouping()));
			case EKind::Point:
				if (PointCount == 1)
				{
					return LOCTEXT("ReturnedStartEnd", "Returned start / end");
				}

				return Target.Index == 0 ? LOCTEXT("ReturnedStart", "Returned start") :
					Target.Index == PointCount - 1 ? LOCTEXT("ReturnedEnd", "Returned end") :
					FText::Format(LOCTEXT("Point", "Path point {0}"), FText::AsNumber(Target.Index));
			case EKind::Segment:
				return FText::Format(LOCTEXT("Segment", "Path segment {0}"), FText::AsNumber(Target.Index));
			case EKind::Polygon:
				return LOCTEXT("Polygon", "Navmesh polygon");
			case EKind::Link:
				return LOCTEXT("Link", "Nav link");
			case EKind::RequestedStart:
				return LOCTEXT("RequestedStart", "Requested start");
			case EKind::RequestedEnd:
				return LOCTEXT("RequestedEnd", "Requested destination");
			case EKind::ProjectedStart:
				return LOCTEXT("ProjectedStart", "Projected start");
			case EKind::ProjectedEnd:
				return LOCTEXT("ProjectedEnd", "Projected destination");
			case EKind::StartExtent:
				return LOCTEXT("StartExtent", "Start search extent");
			case EKind::EndExtent:
				return LOCTEXT("EndExtent", "Destination search extent");
			case EKind::DestinationGap:
				return LOCTEXT("Gap", "Gap to requested destination");
		}

		return FText::GetEmpty();
	}
}

#undef LOCTEXT_NAMESPACE

