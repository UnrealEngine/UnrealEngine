// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AITestsCommon.h"
#include "MassNavMeshNavigationFragments.h"
#include "MassNavMeshNavigationUtils.h"
#include "NavCorridor.h"
#include "NavMesh/NavMeshPath.h"

namespace UE::Mass::Navigation::NavMesh::Tests
{

constexpr double PortalSpacing = 100.;

/** Builds portals along +X, PortalSpacing apart, starting at StartX. */
TArray<FNavCorridorPortal> MakePortals(const int32 NumPortals, const double StartX = 0.)
{
	TArray<FNavCorridorPortal> Portals;
	for (int32 PortalIndex = 0; PortalIndex < NumPortals; PortalIndex++)
	{
		const FVector Location(StartX + PortalIndex * PortalSpacing, 0., 0.);
		FNavCorridorPortal& Portal = Portals.AddDefaulted_GetRef();
		Portal.Location = Location;
		Portal.Left = Location + FVector(0., 50., 0.);
		Portal.Right = Location - FVector(0., 50., 0.);
		Portal.PathPointIndex = (int16)PortalIndex;
	}
	return Portals;
}

TSharedPtr<FNavCorridor> MakeCorridor(const int32 NumPortals)
{
	TSharedPtr<FNavCorridor> Corridor = MakeShared<FNavCorridor>();
	Corridor->Portals = MakePortals(NumPortals);
	return Corridor;
}

//----------------------------------------------------------------------//
// FMassNavMeshShortPathFragment::RequestShortPath
//----------------------------------------------------------------------//

struct FShortPath_FullPartial : FAITestBase
{
	virtual bool InstantTest() override
	{
		FMassNavMeshShortPathFragment ShortPath;
		ShortPath.RequestShortPath(MakeCorridor(20), /*InNavCorridorStartIndex*/0, /*InNumLeadingPoints*/0, /*InEndReachedDistance*/20.f);

		AITEST_EQUAL("A short path in the middle of a long corridor is expected to be full",
			(int32)ShortPath.NumPoints, (int32)FMassNavMeshShortPathFragment::MaxPoints);
		AITEST_TRUE("A short path in the middle of a long corridor is expected to be partial", ShortPath.bPartialResult);
		AITEST_EQUAL("The update point is expected NumPointsBeyondUpdate points before the end",
			(int32)ShortPath.UpdatePointIndex, FMassNavMeshShortPathFragment::MaxPoints - FMassNavMeshShortPathFragment::NumPointsBeyondUpdate);
		AITEST_FALSE("A regular update point is expected to be done when the move target reaches it", ShortPath.bAgentMustReachUpdatePoint);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FShortPath_FullPartial, "System.Mass.Navigation.NavMesh.ShortPath.FullPartial");

struct FShortPath_Final : FAITestBase
{
	virtual bool InstantTest() override
	{
		FMassNavMeshShortPathFragment ShortPath;
		ShortPath.RequestShortPath(MakeCorridor(5), /*InNavCorridorStartIndex*/0, /*InNumLeadingPoints*/0, /*InEndReachedDistance*/20.f);

		AITEST_EQUAL("A short path reaching the end of the corridor is expected to copy all remaining portals", (int32)ShortPath.NumPoints, 5);
		AITEST_FALSE("A short path reaching the end of the corridor is not expected to be partial", ShortPath.bPartialResult);
		AITEST_EQUAL("The update point of a final short path is expected to be its last point", (int32)ShortPath.UpdatePointIndex, 4);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FShortPath_Final, "System.Mass.Navigation.NavMesh.ShortPath.Final");

struct FShortPath_UpdateAtPortal : FAITestBase
{
	virtual bool InstantTest() override
	{
		FMassNavMeshShortPathFragment ShortPath;
		ShortPath.RequestShortPath(MakeCorridor(20), /*InNavCorridorStartIndex*/0, /*InNumLeadingPoints*/0,
			/*InEndReachedDistance*/20.f, /*InUpdatePortalIndex*/3,
			/*InUpdatePointReachRadius*/50.f, /*InUpdatePointReachHeight*/20.f);

		AITEST_TRUE("A short path updating at a portal is expected to be partial", ShortPath.bPartialResult);
		AITEST_EQUAL("The reach height is expected to be the requested one", ShortPath.UpdatePointReachHeight, 20.f);
		AITEST_EQUAL("The requested portal is expected to be the update point", (int32)ShortPath.UpdatePointIndex, 3);
		AITEST_TRUE("The agent is expected to have to reach the requested portal", ShortPath.bAgentMustReachUpdatePoint);
		AITEST_EQUAL("The reach radius is expected to be the requested one", ShortPath.UpdatePointReachRadius, 50.f);
		AITEST_EQUAL("Block detection is expected to be off until the task sets a timeout", ShortPath.UpdatePointBlockTimeout, 0.f);
		AITEST_FALSE("A new short path is not expected to be blocked", ShortPath.bBlocked);
		AITEST_EQUAL("The short path is expected to stop NumPointsBeyondUpdate points past the update point",
			(int32)ShortPath.NumPoints, 3 + 1 + FMassNavMeshShortPathFragment::NumPointsBeyondUpdate);
		AITEST_EQUAL("The last point is expected to be the last copied portal",
			ShortPath.Points[ShortPath.NumPoints - 1].Position, FVector((ShortPath.NumPoints - 1) * PortalSpacing, 0., 0.));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FShortPath_UpdateAtPortal, "System.Mass.Navigation.NavMesh.ShortPath.UpdateAtPortal");

struct FShortPath_UpdateAtPortalWithLeadingPoints : FAITestBase
{
	virtual bool InstantTest() override
	{
		FMassNavMeshShortPathFragment ShortPath;
		ShortPath.RequestShortPath(MakeCorridor(20), /*InNavCorridorStartIndex*/4, /*InNumLeadingPoints*/1,
			/*InEndReachedDistance*/20.f, /*InUpdatePortalIndex*/6);

		AITEST_EQUAL("The update point is expected relative to the start of the short path", (int32)ShortPath.UpdatePointIndex, 2);
		AITEST_EQUAL("The update point is expected at the requested portal",
			ShortPath.Points[ShortPath.UpdatePointIndex].Position, FVector(6. * PortalSpacing, 0., 0.));
		AITEST_EQUAL("Progress is expected to start after the leading points", ShortPath.MoveTargetProgressDistance, (float)PortalSpacing);
		AITEST_EQUAL("The agent's progress is expected to start at the start of the short path, until the task carries it over",
			ShortPath.EntityProgressDistance, 0.f);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FShortPath_UpdateAtPortalWithLeadingPoints, "System.Mass.Navigation.NavMesh.ShortPath.UpdateAtPortalWithLeadingPoints");

struct FShortPath_UpdateAtPortalOutOfReach : FAITestBase
{
	virtual bool InstantTest() override
	{
		FMassNavMeshShortPathFragment ShortPath;
		ShortPath.RequestShortPath(MakeCorridor(20), /*InNavCorridorStartIndex*/0, /*InNumLeadingPoints*/0,
			/*InEndReachedDistance*/20.f, /*InUpdatePortalIndex*/9);

		AITEST_EQUAL("A portal beyond the reach of the short path is expected to be ignored",
			(int32)ShortPath.NumPoints, (int32)FMassNavMeshShortPathFragment::MaxPoints);
		AITEST_EQUAL("A portal beyond the reach of the short path is expected to leave the regular update point",
			(int32)ShortPath.UpdatePointIndex, FMassNavMeshShortPathFragment::MaxPoints - FMassNavMeshShortPathFragment::NumPointsBeyondUpdate);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FShortPath_UpdateAtPortalOutOfReach, "System.Mass.Navigation.NavMesh.ShortPath.UpdateAtPortalOutOfReach");

struct FShortPath_UpdateAtStartPortal : FAITestBase
{
	virtual bool InstantTest() override
	{
		FMassNavMeshShortPathFragment ShortPath;
		ShortPath.RequestShortPath(MakeCorridor(20), /*InNavCorridorStartIndex*/2, /*InNumLeadingPoints*/0,
			/*InEndReachedDistance*/20.f, /*InUpdatePortalIndex*/2);

		AITEST_EQUAL("The first point cannot be the update point, so the request is expected to be ignored",
			(int32)ShortPath.UpdatePointIndex, FMassNavMeshShortPathFragment::MaxPoints - FMassNavMeshShortPathFragment::NumPointsBeyondUpdate);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FShortPath_UpdateAtStartPortal, "System.Mass.Navigation.NavMesh.ShortPath.UpdateAtStartPortal");

struct FShortPath_UpdateAtPortalNearEnd : FAITestBase
{
	virtual bool InstantTest() override
	{
		// The portal is followed by a single portal, fewer than NumPointsBeyondUpdate.
		FMassNavMeshShortPathFragment ShortPath;
		ShortPath.RequestShortPath(MakeCorridor(6), /*InNavCorridorStartIndex*/0, /*InNumLeadingPoints*/0,
			/*InEndReachedDistance*/20.f, /*InUpdatePortalIndex*/4);

		AITEST_EQUAL("All remaining portals are expected to be copied", (int32)ShortPath.NumPoints, 6);
		AITEST_TRUE("The short path is expected to stay partial so that reaching the portal requests the next one", ShortPath.bPartialResult);
		AITEST_EQUAL("The requested portal is expected to be the update point", (int32)ShortPath.UpdatePointIndex, 4);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FShortPath_UpdateAtPortalNearEnd, "System.Mass.Navigation.NavMesh.ShortPath.UpdateAtPortalNearEnd");

struct FShortPath_UpdateAtLastPortal : FAITestBase
{
	virtual bool InstantTest() override
	{
		FMassNavMeshShortPathFragment ShortPath;
		ShortPath.RequestShortPath(MakeCorridor(5), /*InNavCorridorStartIndex*/0, /*InNumLeadingPoints*/0,
			/*InEndReachedDistance*/20.f, /*InUpdatePortalIndex*/4);

		AITEST_FALSE("A portal at the end of the path is the end of the path, so the short path is not expected to be partial",
			ShortPath.bPartialResult);
		AITEST_TRUE("The agent itself is expected to have to reach a requested portal at the end of the path, not only arrive near it",
			ShortPath.bAgentMustReachUpdatePoint);
		AITEST_EQUAL("The update point is expected to be the last point", (int32)ShortPath.UpdatePointIndex, 4);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FShortPath_UpdateAtLastPortal, "System.Mass.Navigation.NavMesh.ShortPath.UpdateAtLastPortal");

struct FShortPath_UpdateAtPortalInFinalShortPath : FAITestBase
{
	virtual bool InstantTest() override
	{
		// The portal is further in than a short path normally reaches, but the rest of the path fits in this short path, so no other one follows.
		FMassNavMeshShortPathFragment ShortPath;
		ShortPath.RequestShortPath(MakeCorridor(FMassNavMeshShortPathFragment::MaxPoints),
			/*InNavCorridorStartIndex*/0, /*InNumLeadingPoints*/0, /*InEndReachedDistance*/20.f,
			/*InUpdatePortalIndex*/FMassNavMeshShortPathFragment::MaxPoints - 2);

		AITEST_EQUAL("All remaining portals are expected to be copied", (int32)ShortPath.NumPoints, (int32)FMassNavMeshShortPathFragment::MaxPoints);
		AITEST_TRUE("The short path is expected to stay partial so that reaching the portal requests the next one", ShortPath.bPartialResult);
		AITEST_EQUAL("The requested portal is expected to be the update point",
			(int32)ShortPath.UpdatePointIndex, FMassNavMeshShortPathFragment::MaxPoints - 2);
		AITEST_TRUE("The agent itself is expected to have to reach the requested portal", ShortPath.bAgentMustReachUpdatePoint);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FShortPath_UpdateAtPortalInFinalShortPath, "System.Mass.Navigation.NavMesh.ShortPath.UpdateAtPortalInFinalShortPath");

//----------------------------------------------------------------------//
// UE::MassNavigation::AppendSectionPortals
//----------------------------------------------------------------------//

struct FPathSections_FirstSection : FAITestBase
{
	virtual bool InstantTest() override
	{
		FNavCorridor PathCorridor;
		FMassNavMeshPathSection Section;
		UE::MassNavigation::AppendSectionPortals(PathCorridor, MakePortals(4), Section, /*bStartsAtPreviousSectionEnd*/false);

		AITEST_EQUAL("All portals of the first section are expected to be appended", PathCorridor.Portals.Num(), 4);
		AITEST_EQUAL("The first section is expected to start at the first portal", Section.StartPortalIndex, 0);
		AITEST_EQUAL("The first section is expected to end at its last portal", Section.EndPortalIndex, 3);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FPathSections_FirstSection, "System.Mass.Navigation.NavMesh.PathSections.FirstSection");

struct FPathSections_SharedBoundary : FAITestBase
{
	virtual bool InstantTest() override
	{
		FNavCorridor PathCorridor;
		FMassNavMeshPathSection WalkSection;
		FMassNavMeshPathSection LinkSection;
		LinkSection.bIsNavLink = true;
		FMassNavMeshPathSection NextWalkSection;
		UE::MassNavigation::AppendSectionPortals(PathCorridor, MakePortals(4), WalkSection, /*bStartsAtPreviousSectionEnd*/false);
		UE::MassNavigation::AppendSectionPortals(PathCorridor, MakePortals(2, 3. * PortalSpacing), LinkSection, /*bStartsAtPreviousSectionEnd*/true);
		UE::MassNavigation::AppendSectionPortals(PathCorridor, MakePortals(3, 4. * PortalSpacing), NextWalkSection,
			/*bStartsAtPreviousSectionEnd*/true);

		AITEST_EQUAL("Sections meeting at the same point are expected to share their boundary portal", PathCorridor.Portals.Num(), 4 + 1 + 2);
		AITEST_EQUAL("The link section is expected to start at the last portal of the previous section",
			LinkSection.StartPortalIndex, WalkSection.EndPortalIndex);
		AITEST_EQUAL("The link section is expected to end one portal later", LinkSection.EndPortalIndex, 4);
		AITEST_EQUAL("The next section is expected to start at the last portal of the link",
			NextWalkSection.StartPortalIndex, LinkSection.EndPortalIndex);
		AITEST_EQUAL("The next section is expected to end at the last portal", NextWalkSection.EndPortalIndex, PathCorridor.Portals.Num() - 1);

		for (int32 PortalIndex = 1; PortalIndex < PathCorridor.Portals.Num(); PortalIndex++)
		{
			AITEST_FALSE("No duplicate portals are expected in the path corridor",
				PathCorridor.Portals[PortalIndex].Location.Equals(PathCorridor.Portals[PortalIndex - 1].Location, 1.));
		}
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FPathSections_SharedBoundary, "System.Mass.Navigation.NavMesh.PathSections.SharedBoundary");

struct FPathSections_Disjoint : FAITestBase
{
	virtual bool InstantTest() override
	{
		FNavCorridor PathCorridor;
		FMassNavMeshPathSection FirstSection;
		FMassNavMeshPathSection SecondSection;
		UE::MassNavigation::AppendSectionPortals(PathCorridor, MakePortals(3), FirstSection, /*bStartsAtPreviousSectionEnd*/false);
		UE::MassNavigation::AppendSectionPortals(PathCorridor, MakePortals(3, 10. * PortalSpacing), SecondSection,
			/*bStartsAtPreviousSectionEnd*/false);

		AITEST_EQUAL("Sections that do not meet are expected to keep all their portals", PathCorridor.Portals.Num(), 6);
		AITEST_EQUAL("A section that does not meet the previous one is expected to start after it",
			SecondSection.StartPortalIndex, FirstSection.EndPortalIndex + 1);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FPathSections_Disjoint, "System.Mass.Navigation.NavMesh.PathSections.Disjoint");

struct FPathSections_TurnBack : FAITestBase
{
	virtual bool InstantTest() override
	{
		// The second section starts where the first ends but heads back along -X, so its portals face the other way.
		TArray<FNavCorridorPortal> BackPortals = MakePortals(3);
		for (int32 PortalIndex = 0; PortalIndex < BackPortals.Num(); PortalIndex++)
		{
			FNavCorridorPortal& Portal = BackPortals[PortalIndex];
			const FVector Location((2 - PortalIndex) * PortalSpacing, 0., 0.);
			Portal.Location = Location;
			Portal.Left = Location - FVector(0., 50., 0.);
			Portal.Right = Location + FVector(0., 50., 0.);
		}

		FNavCorridor PathCorridor;
		FMassNavMeshPathSection FirstSection;
		FMassNavMeshPathSection SecondSection;
		UE::MassNavigation::AppendSectionPortals(PathCorridor, MakePortals(3), FirstSection, /*bStartsAtPreviousSectionEnd*/false);
		UE::MassNavigation::AppendSectionPortals(PathCorridor, BackPortals, SecondSection, /*bStartsAtPreviousSectionEnd*/true);

		AITEST_EQUAL("Sections meeting with opposite portal orientations are expected to keep both boundary portals", PathCorridor.Portals.Num(), 6);
		AITEST_EQUAL("The second section is expected to start at its own first portal",
			SecondSection.StartPortalIndex, FirstSection.EndPortalIndex + 1);
		AITEST_EQUAL("The second section's first portal is expected to keep its own orientation",
			PathCorridor.Portals[SecondSection.StartPortalIndex].Left, BackPortals[0].Left);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FPathSections_TurnBack, "System.Mass.Navigation.NavMesh.PathSections.TurnBack");

struct FPathSections_RightAngle : FAITestBase
{
	virtual bool InstantTest() override
	{
		// The second section starts where the first ends and heads along +Y, so its portals are at a right angle to the first section's.
		TArray<FNavCorridorPortal> SidePortals = MakePortals(3);
		for (int32 PortalIndex = 0; PortalIndex < SidePortals.Num(); PortalIndex++)
		{
			FNavCorridorPortal& Portal = SidePortals[PortalIndex];
			const FVector Location(2. * PortalSpacing, PortalIndex * PortalSpacing, 0.);
			Portal.Location = Location;
			Portal.Left = Location - FVector(50., 0., 0.);
			Portal.Right = Location + FVector(50., 0., 0.);
		}

		FNavCorridor PathCorridor;
		FMassNavMeshPathSection FirstSection;
		FMassNavMeshPathSection SecondSection;
		UE::MassNavigation::AppendSectionPortals(PathCorridor, MakePortals(3), FirstSection, /*bStartsAtPreviousSectionEnd*/false);
		UE::MassNavigation::AppendSectionPortals(PathCorridor, SidePortals, SecondSection, /*bStartsAtPreviousSectionEnd*/true);

		AITEST_EQUAL("Sections meeting at a right angle are expected to keep both boundary portals", PathCorridor.Portals.Num(), 6);
		AITEST_EQUAL("The second section is expected to start after the last portal of the first",
			SecondSection.StartPortalIndex, FirstSection.EndPortalIndex + 1);
		AITEST_EQUAL("The first section's last portal is expected to keep its own orientation",
			PathCorridor.Portals[FirstSection.EndPortalIndex].Left, FVector(2. * PortalSpacing, 50., 0.));
		AITEST_EQUAL("The second section's first portal is expected to keep its own orientation",
			PathCorridor.Portals[SecondSection.StartPortalIndex].Left, SidePortals[0].Left);

		const FMassNavMeshPathSection Sections[] = { FirstSection, SecondSection };
		FMassNavMeshShortPathFragment ShortPath;
		ShortPath.RequestShortPath(MakeShared<FNavCorridor>(PathCorridor), /*InNavCorridorStartIndex*/0, /*InNumLeadingPoints*/0,
			/*InEndReachedDistance*/20.f, /*InUpdatePortalIndex*/INDEX_NONE, /*InUpdatePointReachRadius*/0.f,
			/*InUpdatePointReachHeight*/UE_BIG_NUMBER, Sections);
		AITEST_TRUE("The short path is expected to have no corridor between the two",
			ShortPath.Points[FirstSection.EndPortalIndex].bNoBoundaryToNext != 0);
		AITEST_FALSE("The short path is expected to have a corridor within a walk section", ShortPath.Points[0].bNoBoundaryToNext != 0);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FPathSections_RightAngle, "System.Mass.Navigation.NavMesh.PathSections.RightAngle");

struct FPathSections_LinkArea : FAITestBase
{
	virtual bool InstantTest() override
	{
		// A link start as the navmesh path gives it: the off-mesh flag, and the area of the link after it with that area's flags.
		FNavMeshNodeFlags LinkStartFlags;
		LinkStartFlags.PathFlags = RECAST_STRAIGHTPATH_OFFMESH_CONNECTION;
		LinkStartFlags.Area = 5;
		LinkStartFlags.AreaFlags = 0x0102;
		FMassNavMeshPathSection Section;
		Section.LinkStart = FNavPathPoint(FVector(100., 0., 0.));
		Section.LinkStart.Flags = LinkStartFlags.Pack();
		UE::MassNavigation::SetNavLinkArea(Section, /*NavData*/nullptr);
		AITEST_EQUAL("The section is expected to have the link's area ID", (int32)Section.LinkAreaID, 5);
		AITEST_EQUAL("The section is expected to have the link's area flags", (int32)Section.LinkAreaFlags, 0x0102);
		AITEST_NULL("Without navigation data, the section is expected to have no area class", Section.LinkAreaClass.Get());
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FPathSections_LinkArea, "System.Mass.Navigation.NavMesh.PathSections.LinkArea");

struct FPathSections_SharedBoundaryKeepsWalkPortal : FAITestBase
{
	virtual bool InstantTest() override
	{
		// The link's portals span a wider corridor than the walk sections' portals, which are clipped to the navmesh.
		TArray<FNavCorridorPortal> LinkPortals = MakePortals(2, 3. * PortalSpacing);
		for (FNavCorridorPortal& Portal : LinkPortals)
		{
			Portal.Left = Portal.Location + FVector(0., 300., 0.);
			Portal.Right = Portal.Location - FVector(0., 300., 0.);
		}
		const TArray<FNavCorridorPortal> WalkPortals = MakePortals(4);
		const TArray<FNavCorridorPortal> NextWalkPortals = MakePortals(3, 4. * PortalSpacing);

		FNavCorridor PathCorridor;
		FMassNavMeshPathSection WalkSection;
		FMassNavMeshPathSection LinkSection;
		LinkSection.bIsNavLink = true;
		FMassNavMeshPathSection NextWalkSection;
		UE::MassNavigation::AppendSectionPortals(PathCorridor, WalkPortals, WalkSection, /*bStartsAtPreviousSectionEnd*/false);
		UE::MassNavigation::AppendSectionPortals(PathCorridor, LinkPortals, LinkSection, /*bStartsAtPreviousSectionEnd*/true);
		UE::MassNavigation::AppendSectionPortals(PathCorridor, NextWalkPortals, NextWalkSection, /*bStartsAtPreviousSectionEnd*/true);

		AITEST_EQUAL("The link is expected to start at the portal the walk before it ends at",
			LinkSection.StartPortalIndex, WalkSection.EndPortalIndex);
		AITEST_EQUAL("The walk after the link is expected to start at the portal the link ends at",
			NextWalkSection.StartPortalIndex, LinkSection.EndPortalIndex);
		AITEST_EQUAL("The portal shared before a link is expected to be the walk section's",
			PathCorridor.Portals[LinkSection.StartPortalIndex].Left, WalkPortals.Last().Left);
		AITEST_EQUAL("The portal shared after a link is expected to be the walk section's",
			PathCorridor.Portals[NextWalkSection.StartPortalIndex].Left, NextWalkPortals[0].Left);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FPathSections_SharedBoundaryKeepsWalkPortal, "System.Mass.Navigation.NavMesh.PathSections.SharedBoundaryKeepsWalkPortal");

struct FPathSections_ShortLinkWithTurns : FAITestBase
{
	virtual bool InstantTest() override
	{
		// A 50 unit link along +X, entered and left turning 59 degrees each way, so that each walk portal could be shared with the link's.
		const double LinkStartX = 3. * PortalSpacing;
		const double LinkEndX = LinkStartX + 50.;
		const FVector TurnedSide(100. * FMath::Sin(FMath::DegreesToRadians(59.)), 100. * FMath::Cos(FMath::DegreesToRadians(59.)), 0.);

		TArray<FNavCorridorPortal> WalkPortals = MakePortals(4);
		WalkPortals.Last().Left = WalkPortals.Last().Location + TurnedSide;
		WalkPortals.Last().Right = WalkPortals.Last().Location - TurnedSide;

		TArray<FNavCorridorPortal> LinkPortals = MakePortals(2, LinkStartX);
		LinkPortals[1].Location.X = LinkEndX;
		for (FNavCorridorPortal& Portal : LinkPortals)
		{
			Portal.Left = Portal.Location + FVector(0., 100., 0.);
			Portal.Right = Portal.Location - FVector(0., 100., 0.);
		}

		TArray<FNavCorridorPortal> NextWalkPortals = MakePortals(3, LinkEndX);
		const FVector MirroredTurnedSide(-TurnedSide.X, TurnedSide.Y, 0.);
		NextWalkPortals[0].Left = NextWalkPortals[0].Location + MirroredTurnedSide;
		NextWalkPortals[0].Right = NextWalkPortals[0].Location - MirroredTurnedSide;

		FNavCorridor PathCorridor;
		FMassNavMeshPathSection WalkSection;
		FMassNavMeshPathSection LinkSection;
		LinkSection.bIsNavLink = true;
		FMassNavMeshPathSection NextWalkSection;
		UE::MassNavigation::AppendSectionPortals(PathCorridor, WalkPortals, WalkSection, /*bStartsAtPreviousSectionEnd*/false);
		UE::MassNavigation::AppendSectionPortals(PathCorridor, LinkPortals, LinkSection, /*bStartsAtPreviousSectionEnd*/true);
		UE::MassNavigation::AppendSectionPortals(PathCorridor, NextWalkPortals, NextWalkSection, /*bStartsAtPreviousSectionEnd*/true);

		for (int32 PortalIndex = 1; PortalIndex < PathCorridor.Portals.Num(); PortalIndex++)
		{
			const FNavCorridorPortal& Portal = PathCorridor.Portals[PortalIndex - 1];
			const FNavCorridorPortal& NextPortal = PathCorridor.Portals[PortalIndex];
			// Portals of a section boundary that were both kept are at the same location, with no corridor between them.
			if (!Portal.Location.Equals(NextPortal.Location, 1.))
			{
				AITEST_TRUE("The corridor is expected not to fold over on its left side", NextPortal.Left.X >= Portal.Left.X);
				AITEST_TRUE("The corridor is expected not to fold over on its right side", NextPortal.Right.X >= Portal.Right.X);
			}
		}
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FPathSections_ShortLinkWithTurns, "System.Mass.Navigation.NavMesh.PathSections.ShortLinkWithTurns");

struct FPathSections_DisplacedBoundaryLocation : FAITestBase
{
	virtual bool InstantTest() override
	{
		// The walk section's corridor moved the location at its end away from the link start, e.g. onto its portal clipped by the navmesh.
		TArray<FNavCorridorPortal> WalkPortals = MakePortals(4);
		WalkPortals.Last().Location.Y = 5.;
		TArray<FNavCorridorPortal> LinkPortals = MakePortals(2, 3. * PortalSpacing);

		FNavCorridor PathCorridor;
		FMassNavMeshPathSection WalkSection;
		FMassNavMeshPathSection LinkSection;
		LinkSection.bIsNavLink = true;
		UE::MassNavigation::AppendSectionPortals(PathCorridor, WalkPortals, WalkSection, /*bStartsAtPreviousSectionEnd*/false);
		UE::MassNavigation::AppendSectionPortals(PathCorridor, LinkPortals, LinkSection, /*bStartsAtPreviousSectionEnd*/true);

		AITEST_EQUAL("A walk section whose end was moved off the link start is expected to keep its own last portal",
			LinkSection.StartPortalIndex, WalkSection.EndPortalIndex + 1);
		AITEST_EQUAL("The walk section's last portal is expected to keep its own location",
			PathCorridor.Portals[WalkSection.EndPortalIndex].Location, WalkPortals.Last().Location);
		AITEST_EQUAL("The link section is expected to start at the link start",
			PathCorridor.Portals[LinkSection.StartPortalIndex].Location, LinkPortals[0].Location);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FPathSections_DisplacedBoundaryLocation, "System.Mass.Navigation.NavMesh.PathSections.DisplacedBoundaryLocation");

struct FShortPath_NoBoundaryAlongNavLink : FAITestBase
{
	virtual bool InstantTest() override
	{
		FNavCorridor PathCorridor;
		FMassNavMeshPathSection Sections[3];
		Sections[1].bIsNavLink = true;
		UE::MassNavigation::AppendSectionPortals(PathCorridor, MakePortals(3), Sections[0], /*bStartsAtPreviousSectionEnd*/false);
		UE::MassNavigation::AppendSectionPortals(PathCorridor, MakePortals(2, 2. * PortalSpacing), Sections[1],
			/*bStartsAtPreviousSectionEnd*/true);
		UE::MassNavigation::AppendSectionPortals(PathCorridor, MakePortals(3, 3. * PortalSpacing), Sections[2],
			/*bStartsAtPreviousSectionEnd*/true);

		FMassNavMeshShortPathFragment ShortPath;
		ShortPath.RequestShortPath(MakeShared<FNavCorridor>(PathCorridor), /*InNavCorridorStartIndex*/0, /*InNumLeadingPoints*/0,
			/*InEndReachedDistance*/20.f, /*InUpdatePortalIndex*/INDEX_NONE, /*InUpdatePointReachRadius*/0.f,
			/*InUpdatePointReachHeight*/UE_BIG_NUMBER, Sections);

		AITEST_TRUE("The nav link's lane is expected to have no corridor sides",
			ShortPath.Points[Sections[1].StartPortalIndex].bNoBoundaryToNext != 0);
		AITEST_FALSE("The walk section before the link is expected to have corridor sides",
			ShortPath.Points[Sections[1].StartPortalIndex - 1].bNoBoundaryToNext != 0);
		AITEST_FALSE("The walk section after the link is expected to have corridor sides",
			ShortPath.Points[Sections[1].EndPortalIndex].bNoBoundaryToNext != 0);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FShortPath_NoBoundaryAlongNavLink, "System.Mass.Navigation.NavMesh.ShortPath.NoBoundaryAlongNavLink");

//----------------------------------------------------------------------//
// UE::MassNavigation::GetUpdatePointReach
//----------------------------------------------------------------------//

/** Short path along +X over MakeCorridor(6), whose update point at portal 3 the agent itself must reach. */
FMassNavMeshShortPathFragment MakeShortPathWithUpdatePoint(const float ReachRadius, const float ReachHeight)
{
	FMassNavMeshShortPathFragment ShortPath;
	ShortPath.RequestShortPath(MakeCorridor(6), /*InNavCorridorStartIndex*/0, /*InNumLeadingPoints*/0, /*InEndReachedDistance*/20.f,
		/*InUpdatePortalIndex*/3, ReachRadius, ReachHeight);
	return ShortPath;
}

/** Reach of the update point for an agent on the segment into it. */
UE::MassNavigation::FMassNavMeshUpdatePointReach GetReachOnLastSegment(const FMassNavMeshShortPathFragment& ShortPath, const FVector& EntityLocation)
{
	const uint8 UpdatePointIndex = ShortPath.UpdatePointIndex;
	const float ClosestDistanceSquare = FMath::PointDistToSegmentSquared(EntityLocation, ShortPath.Points[UpdatePointIndex - 1].Position,
		ShortPath.Points[UpdatePointIndex].Position);
	return UE::MassNavigation::GetUpdatePointReach(ShortPath, EntityLocation, UpdatePointIndex, /*ClosestSegmentIndex*/UpdatePointIndex - 1,
		ClosestDistanceSquare);
}

struct FUpdatePointReach_PastPoint : FAITestBase
{
	virtual bool InstantTest() override
	{
		const FMassNavMeshShortPathFragment ShortPath = MakeShortPathWithUpdatePoint(/*ReachRadius*/0.f, /*ReachHeight*/UE_BIG_NUMBER);
		AITEST_TRUE("The agent itself is expected to have to reach the update point", ShortPath.bAgentMustReachUpdatePoint != 0);
		const double UpdateX = 3. * PortalSpacing;

		AITEST_FALSE("An agent short of the update point is expected not to have reached it",
			GetReachOnLastSegment(ShortPath, FVector(UpdateX - 10., 0., 0.)).bReached);
		AITEST_TRUE("An agent just past the update point is expected to have reached it",
			GetReachOnLastSegment(ShortPath, FVector(UpdateX + 1., 0., 0.)).bReached);
		AITEST_FALSE("An agent past the update point but outside the corridor there is expected not to have reached it",
			GetReachOnLastSegment(ShortPath, FVector(UpdateX + 10., 80., 0.)).bReached);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FUpdatePointReach_PastPoint, "System.Mass.Navigation.NavMesh.UpdatePointReach.PastPoint");

struct FUpdatePointReach_ReachRadiusAndHeight : FAITestBase
{
	virtual bool InstantTest() override
	{
		const double UpdateX = 3. * PortalSpacing;
		const FMassNavMeshShortPathFragment ShortPath = MakeShortPathWithUpdatePoint(/*ReachRadius*/20.f, /*ReachHeight*/10.f);

		AITEST_TRUE("An agent within the reach radius of the update point is expected to have reached it",
			GetReachOnLastSegment(ShortPath, FVector(UpdateX - 15., 0., 0.)).bReached);
		AITEST_FALSE("An agent outside the reach radius of the update point is expected not to have reached it",
			GetReachOnLastSegment(ShortPath, FVector(UpdateX - 25., 0., 0.)).bReached);
		AITEST_FALSE("An agent past the update point but beyond the reach height is expected not to have reached it",
			GetReachOnLastSegment(ShortPath, FVector(UpdateX + 1., 0., 50.)).bReached);

		// The corridor is 50 units wide on either side.
		const FMassNavMeshShortPathFragment WideReachShortPath = MakeShortPathWithUpdatePoint(/*ReachRadius*/60.f, /*ReachHeight*/10.f);
		AITEST_FALSE("An agent past the update point, outside the corridor and the reach radius, is expected not to have reached it",
			GetReachOnLastSegment(WideReachShortPath, FVector(UpdateX + 40., 55., 0.)).bReached);
		AITEST_TRUE("An agent outside the corridor but within the reach radius is expected to have reached it",
			GetReachOnLastSegment(WideReachShortPath, FVector(UpdateX + 20., 55., 0.)).bReached);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FUpdatePointReach_ReachRadiusAndHeight, "System.Mass.Navigation.NavMesh.UpdatePointReach.ReachRadiusAndHeight");

/** Portals at Locations, 50 units to either side in Y. */
TArray<FNavCorridorPortal> MakePortalsAt(TConstArrayView<FVector> Locations)
{
	TArray<FNavCorridorPortal> Portals;
	for (const FVector& Location : Locations)
	{
		FNavCorridorPortal& Portal = Portals.AddDefaulted_GetRef();
		Portal.Location = Location;
		Portal.Left = Location + FVector(0., 50., 0.);
		Portal.Right = Location - FVector(0., 50., 0.);
	}
	return Portals;
}

/** Corridor of a walk, a nav link and a walk, each from the end of the one before. */
TSharedPtr<FNavCorridor> MakeWalkLinkWalkCorridor(TConstArrayView<FVector> FirstWalk, TConstArrayView<FVector> Link,
	TConstArrayView<FVector> LastWalk, FMassNavMeshPathSection (&OutSections)[3])
{
	TSharedPtr<FNavCorridor> Corridor = MakeShared<FNavCorridor>();
	OutSections[1].bIsNavLink = true;
	UE::MassNavigation::AppendSectionPortals(*Corridor, MakePortalsAt(FirstWalk), OutSections[0], /*bStartsAtPreviousSectionEnd*/false);
	UE::MassNavigation::AppendSectionPortals(*Corridor, MakePortalsAt(Link), OutSections[1], /*bStartsAtPreviousSectionEnd*/true);
	UE::MassNavigation::AppendSectionPortals(*Corridor, MakePortalsAt(LastWalk), OutSections[2], /*bStartsAtPreviousSectionEnd*/true);
	return Corridor;
}

struct FShortPath_ManySections : FAITestBase
{
	virtual bool InstantTest() override
	{
		// Walks of two portals and links between them, alternating along +X, each from the end of the one before, every other boundary kept
		// apart, e.g. where a walk corridor moves its end off the link end.
		constexpr int32 NumSections = 21;
		TArray<FMassNavMeshPathSection> Sections;
		Sections.SetNum(NumSections);
		const TSharedPtr<FNavCorridor> Corridor = MakeShared<FNavCorridor>();
		double X = 0.;
		for (int32 SectionIndex = 0; SectionIndex < NumSections; SectionIndex++)
		{
			Sections[SectionIndex].bIsNavLink = SectionIndex % 2 == 1;
			const bool bStartsAtPreviousSectionEnd = SectionIndex > 0 && SectionIndex % 4 != 2;
			if (!bStartsAtPreviousSectionEnd && SectionIndex > 0)
			{
				X += 1.;
			}
			UE::MassNavigation::AppendSectionPortals(*Corridor, MakePortalsAt({ FVector(X, 0., 0.), FVector(X + 100., 0., 0.) }),
				Sections[SectionIndex], bStartsAtPreviousSectionEnd);
			X += 100.;
		}

		// Short paths from every start, each flag checked against the sections directly.
		for (int32 StartIndex = 0; StartIndex + 1 < Corridor->Portals.Num(); StartIndex++)
		{
			FMassNavMeshShortPathFragment ShortPath;
			ShortPath.RequestShortPath(Corridor, StartIndex, /*InNumLeadingPoints*/0, /*InEndReachedDistance*/20.f,
				/*InUpdatePortalIndex*/INDEX_NONE, /*InUpdatePointReachRadius*/0.f, /*InUpdatePointReachHeight*/20.f, Sections);
			uint8 ExpectedLastNavLinkEndPointIndex = 0;
			for (int32 PointIndex = 0; PointIndex < ShortPath.NumPoints; PointIndex++)
			{
				const int32 PortalIndex = StartIndex + PointIndex;
				bool bExpectedNavLinkToNext = false;
				bool bExpectedNoBoundaryToNext = false;
				for (int32 SectionIndex = 0; SectionIndex < NumSections; SectionIndex++)
				{
					const FMassNavMeshPathSection& Section = Sections[SectionIndex];
					const bool bAlongNavLink = Section.bIsNavLink && PortalIndex >= Section.StartPortalIndex && PortalIndex < Section.EndPortalIndex;
					bExpectedNavLinkToNext |= bAlongNavLink;
					bExpectedNoBoundaryToNext |= bAlongNavLink || (PortalIndex == Section.EndPortalIndex && Sections.IsValidIndex(SectionIndex + 1)
						&& Sections[SectionIndex + 1].StartPortalIndex == PortalIndex + 1);
					if (Section.bIsNavLink && Section.EndPortalIndex == PortalIndex && Section.StartPortalIndex >= StartIndex)
					{
						ExpectedLastNavLinkEndPointIndex = (uint8)PointIndex;
					}
				}
				AITEST_EQUAL("A point is expected to be along a nav link as its sections say", ShortPath.Points[PointIndex].bNavLinkToNext != 0,
					bExpectedNavLinkToNext);
				AITEST_EQUAL("A point is expected to have no boundary to the next as its sections say",
					ShortPath.Points[PointIndex].bNoBoundaryToNext != 0, bExpectedNoBoundaryToNext);
			}
			AITEST_EQUAL("The last nav link end is expected where its sections say", ShortPath.LastNavLinkEndPointIndex,
				ExpectedLastNavLinkEndPointIndex);
		}
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FShortPath_ManySections, "System.Mass.Navigation.NavMesh.ShortPath.ManySections");

struct FPointPass_Turn : FAITestBase
{
	virtual bool InstantTest() override
	{
		// A walk along +X, then a left turn of 90 degrees at (200, 0) to go along +Y. The portals are 100 units wide.
		const TSharedPtr<FNavCorridor> Corridor = MakeShared<FNavCorridor>();
		Corridor->Portals = MakePortalsAt({ FVector(0., 0., 0.), FVector(200., 0., 0.), FVector(200., 200., 0.), FVector(200., 400., 0.) });
		FMassNavMeshShortPathFragment ShortPath;
		ShortPath.RequestShortPath(Corridor, /*InNavCorridorStartIndex*/0, /*InNumLeadingPoints*/0, /*InEndReachedDistance*/20.f,
			/*InUpdatePortalIndex*/3, /*InUpdatePointReachRadius*/0.f, /*InUpdatePointReachHeight*/20.f);
		AITEST_EQUAL("The corner is expected to be a point before the update point", (int32)ShortPath.UpdatePointIndex, 3);

		const auto HasPassed = [&ShortPath](const FVector& EntityLocation, const float MoveTargetPastPointDistance)
			{
				return UE::MassNavigation::HasAgentPassedPoint(ShortPath, /*PointIndex*/1, EntityLocation, MoveTargetPastPointDistance);
			};
		AITEST_FALSE("An agent short of the corner is expected not to have passed it", HasPassed(FVector(150., 0., 0.), 0.f));
		AITEST_TRUE("An agent just past the corner is expected to have passed it", HasPassed(FVector(210., 10., 0.), 0.f));
		AITEST_TRUE("An agent pushed around the outside of the corner is expected to have passed it", HasPassed(FVector(240., -30., 0.), 0.f));
		AITEST_FALSE("An agent past the gate but far to the outside of the corner is expected not to have passed it",
			HasPassed(FVector(500., -200., 0.), 0.f));
		AITEST_TRUE("An agent cutting a right angle well inside is expected to have passed it, whatever the move target does",
			HasPassed(FVector(170., 60., 0.), 0.f));
		AITEST_FALSE("An agent inside the turn further than the segment out of it is long is expected not to have passed it",
			HasPassed(FVector(40., 230., 0.), 0.f));

		// A short step back after a nav link end, then a right angle, as where a link lands next to an area the path goes around. An agent
		// that cut straight across, from the link end, is past the corner, though behind the start of the short segment into it, and though the
		// move target, held back while the agent doesn't pass, is only a little past the corner.
		const TSharedPtr<FNavCorridor> StepBackCorridor = MakeShared<FNavCorridor>();
		StepBackCorridor->Portals = MakePortalsAt({ FVector(0., 58., 0.), FVector(0., 0., 0.), FVector(304., 0., 0.), FVector(300., 308., 0.) });
		FMassNavMeshShortPathFragment StepBackShortPath;
		StepBackShortPath.RequestShortPath(StepBackCorridor, /*InNavCorridorStartIndex*/0, /*InNumLeadingPoints*/0, /*InEndReachedDistance*/20.f,
			/*InUpdatePortalIndex*/3, /*InUpdatePointReachRadius*/0.f, /*InUpdatePointReachHeight*/20.f);
		AITEST_TRUE("An agent that cut a right angle after a short step back is expected to have passed it",
			UE::MassNavigation::HasAgentPassedPoint(StepBackShortPath, /*PointIndex*/1, FVector(204., 116., 0.), 90.f));
		AITEST_FALSE("An agent far inside that right angle is expected not to have passed it",
			UE::MassNavigation::HasAgentPassedPoint(StepBackShortPath, /*PointIndex*/1, FVector(500., 200., 0.), 90.f));

		// The same step back, then a sharp turn back the way the link came, as the corridor can make it. The agent that cut across from the
		// link end is far nearer the segment out of the turn, so it has passed it, whatever the held back move target does.
		const TSharedPtr<FNavCorridor> SharpBackCorridor = MakeShared<FNavCorridor>();
		SharpBackCorridor->Portals = MakePortalsAt({ FVector(0., 58., 0.), FVector(0., 0., 0.), FVector(158., 144., 0.), FVector(300., 308., 0.) });
		FMassNavMeshShortPathFragment SharpBackShortPath;
		SharpBackShortPath.RequestShortPath(SharpBackCorridor, /*InNavCorridorStartIndex*/0, /*InNumLeadingPoints*/0, /*InEndReachedDistance*/20.f,
			/*InUpdatePortalIndex*/3, /*InUpdatePointReachRadius*/0.f, /*InUpdatePointReachHeight*/20.f);
		AITEST_TRUE("An agent that cut a sharp turn after a short step back, nearer the way out, is expected to have passed it",
			UE::MassNavigation::HasAgentPassedPoint(SharpBackShortPath, /*PointIndex*/1, FVector(198., 94., 0.), 76.f));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FPointPass_Turn, "System.Mass.Navigation.NavMesh.PointPass.Turn");

struct FPointPass_SharpTurn : FAITestBase
{
	virtual bool InstantTest() override
	{
		// A walk along +X, then a sharp left turn at (200, 0) back toward (20, 30), as around the end of a thin wall.
		const TSharedPtr<FNavCorridor> Corridor = MakeShared<FNavCorridor>();
		Corridor->Portals = MakePortalsAt({ FVector(0., 0., 0.), FVector(200., 0., 0.), FVector(20., 30., 0.), FVector(-100., 30., 0.) });
		FMassNavMeshShortPathFragment ShortPath;
		ShortPath.RequestShortPath(Corridor, /*InNavCorridorStartIndex*/0, /*InNumLeadingPoints*/0, /*InEndReachedDistance*/20.f,
			/*InUpdatePortalIndex*/3, /*InUpdatePointReachRadius*/0.f, /*InUpdatePointReachHeight*/20.f);

		const auto HasPassed = [&ShortPath](const FVector& EntityLocation, const float MoveTargetPastPointDistance)
			{
				return UE::MassNavigation::HasAgentPassedPoint(ShortPath, /*PointIndex*/1, EntityLocation, MoveTargetPastPointDistance);
			};
		AITEST_TRUE("An agent around the turn is expected to have passed it", HasPassed(FVector(210., 10., 0.), 0.f));
		AITEST_FALSE("An agent near the start of the segment into the turn, on that segment, is expected not to have passed it",
			HasPassed(FVector(40., 5., 0.), 200.f));
		AITEST_TRUE("An agent near the start of the segment into the turn, but nearer the way back, is expected to have passed it",
			HasPassed(FVector(40., 25., 0.), 200.f));

		// A near U-turn still has a gate. An agent that steering turns back short of the point, toward the way back, passes it once the move
		// target is that far past it.
		const TSharedPtr<FNavCorridor> UTurnCorridor = MakeShared<FNavCorridor>();
		UTurnCorridor->Portals = MakePortalsAt({ FVector(0., 0., 0.), FVector(200., 0., 0.), FVector(20., 10., 0.), FVector(-100., 10., 0.) });
		FMassNavMeshShortPathFragment UTurnShortPath;
		UTurnShortPath.RequestShortPath(UTurnCorridor, /*InNavCorridorStartIndex*/0, /*InNumLeadingPoints*/0, /*InEndReachedDistance*/20.f,
			/*InUpdatePortalIndex*/3, /*InUpdatePointReachRadius*/0.f, /*InUpdatePointReachHeight*/20.f);
		AITEST_FALSE("An agent still on the way into a near U-turn is expected not to have passed it",
			UE::MassNavigation::HasAgentPassedPoint(UTurnShortPath, /*PointIndex*/1, FVector(170., -5., 0.), 0.f));
		AITEST_TRUE("An agent turned back short of a near U-turn is expected to have passed it once the move target is that far past it",
			UE::MassNavigation::HasAgentPassedPoint(UTurnShortPath, /*PointIndex*/1, FVector(170., 3., 0.), 50.f));

		// Turning right back, there is no turn to halve, so the point is passed past the end of the segment into it, but only near the path.
		const TSharedPtr<FNavCorridor> BackCorridor = MakeShared<FNavCorridor>();
		BackCorridor->Portals = MakePortalsAt({ FVector(0., 0., 0.), FVector(200., 0., 0.), FVector(100., 0., 0.), FVector(0., 0., 0.) });
		FMassNavMeshShortPathFragment BackShortPath;
		BackShortPath.RequestShortPath(BackCorridor, /*InNavCorridorStartIndex*/0, /*InNumLeadingPoints*/0, /*InEndReachedDistance*/20.f,
			/*InUpdatePortalIndex*/3, /*InUpdatePointReachRadius*/0.f, /*InUpdatePointReachHeight*/20.f);
		AITEST_TRUE("An agent past the point where the path turns right back is expected to have passed it",
			UE::MassNavigation::HasAgentPassedPoint(BackShortPath, /*PointIndex*/1, FVector(205., 10., 0.), 0.f));
		AITEST_FALSE("An agent past that point but far to its side is expected not to have passed it",
			UE::MassNavigation::HasAgentPassedPoint(BackShortPath, /*PointIndex*/1, FVector(210., 500., 0.), 0.f));

		// Two portals kept at the same spot, as at a link end where the path turns back: the second is passed with the first, even by an
		// agent that cut across from there, away from both.
		const TSharedPtr<FNavCorridor> KeptCorridor = MakeShared<FNavCorridor>();
		KeptCorridor->Portals = MakePortalsAt({ FVector(0., 0., 0.), FVector(200., 0., 0.), FVector(200., 0., 0.), FVector(100., 0., 0.) });
		FMassNavMeshShortPathFragment KeptShortPath;
		KeptShortPath.RequestShortPath(KeptCorridor, /*InNavCorridorStartIndex*/0, /*InNumLeadingPoints*/0, /*InEndReachedDistance*/20.f,
			/*InUpdatePortalIndex*/3, /*InUpdatePointReachRadius*/0.f, /*InUpdatePointReachHeight*/20.f);
		AITEST_TRUE("The second of two portals at the same spot is expected to be passed wherever the agent is",
			UE::MassNavigation::HasAgentPassedPoint(KeptShortPath, /*PointIndex*/2, FVector(150., 200., 0.), 0.f));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FPointPass_SharpTurn, "System.Mass.Navigation.NavMesh.PointPass.SharpTurn");

struct FUpdatePointReach_VerticalLinkEnd : FAITestBase
{
	virtual bool InstantTest() override
	{
		// A walk along +X to the bottom of a vertical link 200 units high, then a walk on along +X, with the link end as the update point.
		FMassNavMeshPathSection Sections[3];
		const TSharedPtr<FNavCorridor> Corridor = MakeWalkLinkWalkCorridor({ FVector(0., 0., 0.), FVector(100., 0., 0.) },
			{ FVector(100., 0., 0.), FVector(100., 0., 200.) }, { FVector(100., 0., 200.), FVector(200., 0., 200.) }, Sections);
		AITEST_EQUAL("The sections are expected to share their boundary portals", Corridor->Portals.Num(), 4);
		FMassNavMeshShortPathFragment ShortPath;
		ShortPath.RequestShortPath(Corridor, /*InNavCorridorStartIndex*/0, /*InNumLeadingPoints*/0, /*InEndReachedDistance*/20.f,
			/*InUpdatePortalIndex*/2, /*InUpdatePointReachRadius*/0.f, /*InUpdatePointReachHeight*/20.f, Sections);
		AITEST_EQUAL("The link end is expected to be the update point", (int32)ShortPath.UpdatePointIndex, 2);

		const auto GetReach = [&ShortPath](const FVector& EntityLocation)
			{
				return UE::MassNavigation::GetUpdatePointReach(ShortPath, EntityLocation, /*UpdatePointIndex*/2, /*ClosestSegmentIndex*/1,
					/*ClosestDistanceSquare*/0.f);
			};
		AITEST_FALSE("An agent partway up the link is expected not to have reached its end", GetReach(FVector(100., 0., 100.)).bReached);
		AITEST_TRUE("An agent at the top of the link, a little off its 2D position, is expected to have reached its end",
			GetReach(FVector(105., 0., 195.)).bReached);
		AITEST_TRUE("The vertical link is expected to be found", GetReach(FVector(100., 0., 100.)).VerticalLinkHeight > 1.);

		// The end of path distance only applies at the end of the path, not at a link end before it.
		FMassNavMeshShortPathFragment NoEndDistanceShortPath;
		NoEndDistanceShortPath.RequestShortPath(Corridor, /*InNavCorridorStartIndex*/0, /*InNumLeadingPoints*/0, /*InEndReachedDistance*/0.f,
			/*InUpdatePortalIndex*/2, /*InUpdatePointReachRadius*/0.f, /*InUpdatePointReachHeight*/20.f, Sections);
		AITEST_TRUE("The short path is expected to be partial", NoEndDistanceShortPath.bPartialResult != 0);
		AITEST_TRUE("Without an end of path distance, an agent at the top of the link, a little off its 2D position, is expected to be at its end",
			UE::MassNavigation::GetUpdatePointReach(NoEndDistanceShortPath, FVector(105., 0., 195.), /*UpdatePointIndex*/2,
				/*ClosestSegmentIndex*/1, /*ClosestDistanceSquare*/0.f).bReached);

		// Without the sections, the same points are walks, and a walk up a slope that steep isn't a vertical link.
		FMassNavMeshShortPathFragment WalkShortPath;
		WalkShortPath.RequestShortPath(Corridor, /*InNavCorridorStartIndex*/0, /*InNumLeadingPoints*/0, /*InEndReachedDistance*/20.f,
			/*InUpdatePortalIndex*/2, /*InUpdatePointReachRadius*/0.f, /*InUpdatePointReachHeight*/20.f);
		AITEST_TRUE("A steep walk is expected not to be taken as a vertical link",
			UE::MassNavigation::GetUpdatePointReach(WalkShortPath, FVector(100., 0., 100.), /*UpdatePointIndex*/2, /*ClosestSegmentIndex*/1,
				/*ClosestDistanceSquare*/0.f).VerticalLinkHeight <= 1.);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FUpdatePointReach_VerticalLinkEnd, "System.Mass.Navigation.NavMesh.UpdatePointReach.VerticalLinkEnd");

struct FUpdatePointReach_LinkEndHeight : FAITestBase
{
	virtual bool InstantTest() override
	{
		// A walk along +X to a link that goes 100 up over 200 along +X, shallower than a vertical link, then a walk on, with the link end
		// as the update point, reached within the half height of a 180 high agent.
		FMassNavMeshPathSection Sections[3];
		const TSharedPtr<FNavCorridor> Corridor = MakeWalkLinkWalkCorridor({ FVector(0., 0., 0.), FVector(100., 0., 0.) },
			{ FVector(100., 0., 0.), FVector(300., 0., 100.) }, { FVector(300., 0., 100.), FVector(400., 0., 100.) }, Sections);
		const auto GetReach = [&Corridor, &Sections](const float ReachHeight, const FVector& EntityLocation)
			{
				FMassNavMeshShortPathFragment ShortPath;
				ShortPath.RequestShortPath(Corridor, /*InNavCorridorStartIndex*/0, /*InNumLeadingPoints*/0, /*InEndReachedDistance*/20.f,
					/*InUpdatePortalIndex*/2, /*InUpdatePointReachRadius*/0.f, ReachHeight, Sections);
				return UE::MassNavigation::GetUpdatePointReach(ShortPath, EntityLocation, /*UpdatePointIndex*/2, /*ClosestSegmentIndex*/1,
					/*ClosestDistanceSquare*/0.f);
			};
		AITEST_TRUE("An agent past the link end on ground 30 below it is expected to have reached it within half its height",
			GetReach(/*ReachHeight*/90.f, FVector(305., 0., 70.)).bReached);
		AITEST_FALSE("Within only the block distance, the same agent is expected not to have reached it",
			GetReach(/*ReachHeight*/FMassNavMeshShortPathFragment::UpdatePointBlockDistance, FVector(305., 0., 70.)).bReached);
		AITEST_FALSE("An agent past the link end on a floor below it is expected not to have reached it",
			GetReach(/*ReachHeight*/90.f, FVector(305., 0., -100.)).bReached);

		// At the end of a vertical link, only the height tells the ends apart, so half the agent's height doesn't apply there.
		FMassNavMeshPathSection VerticalSections[3];
		const TSharedPtr<FNavCorridor> VerticalCorridor = MakeWalkLinkWalkCorridor({ FVector(0., 0., 0.), FVector(100., 0., 0.) },
			{ FVector(100., 0., 0.), FVector(100., 0., 200.) }, { FVector(100., 0., 200.), FVector(200., 0., 200.) }, VerticalSections);
		FMassNavMeshShortPathFragment VerticalShortPath;
		VerticalShortPath.RequestShortPath(VerticalCorridor, /*InNavCorridorStartIndex*/0, /*InNumLeadingPoints*/0, /*InEndReachedDistance*/20.f,
			/*InUpdatePortalIndex*/2, /*InUpdatePointReachRadius*/0.f, /*InUpdatePointReachHeight*/90.f, VerticalSections);
		AITEST_FALSE("An agent 30 below the top of a vertical link is expected not to have reached its end",
			UE::MassNavigation::GetUpdatePointReach(VerticalShortPath, FVector(105., 0., 170.), /*UpdatePointIndex*/2,
				/*ClosestSegmentIndex*/1, /*ClosestDistanceSquare*/0.f).bReached);
		AITEST_TRUE("An agent at the top of a vertical link is expected to have reached its end",
			UE::MassNavigation::GetUpdatePointReach(VerticalShortPath, FVector(105., 0., 195.), /*UpdatePointIndex*/2,
				/*ClosestSegmentIndex*/1, /*ClosestDistanceSquare*/0.f).bReached);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FUpdatePointReach_LinkEndHeight, "System.Mass.Navigation.NavMesh.UpdatePointReach.LinkEndHeight");

struct FUpdatePointReach_LastSegmentStart : FAITestBase
{
	virtual bool InstantTest() override
	{
		// A walk along +X whose end portal at (200, 0) is kept next to the start portal of a link turning left there, as when their sides
		// face too differently to share one.
		const TSharedPtr<FNavCorridor> Corridor = MakeShared<FNavCorridor>();
		Corridor->Portals = MakePortalsAt({ FVector(0., 0., 0.), FVector(100., 0., 0.), FVector(200., 0., 0.), FVector(200., 0., 0.),
			FVector(200., 200., 0.) });
		FMassNavMeshShortPathFragment ShortPath;
		ShortPath.RequestShortPath(Corridor, /*InNavCorridorStartIndex*/0, /*InNumLeadingPoints*/0, /*InEndReachedDistance*/20.f,
			/*InUpdatePortalIndex*/3, /*InUpdatePointReachRadius*/0.f, /*InUpdatePointReachHeight*/20.f);
		AITEST_EQUAL("The link start is expected to be the update point", (int32)ShortPath.UpdatePointIndex, 3);

		AITEST_EQUAL("The last segment into the link start is expected to be the walk's approach, not the joint of the two portals",
			UE::MassNavigation::GetLastSegmentStartIndex(ShortPath, /*PointIndex*/3), 1);
		AITEST_EQUAL("The last segment into the walk's end portal is expected to start at the point before it",
			UE::MassNavigation::GetLastSegmentStartIndex(ShortPath, /*PointIndex*/2), 1);

		// The two portals can be kept up to a unit apart.
		const TSharedPtr<FNavCorridor> GapCorridor = MakeShared<FNavCorridor>();
		GapCorridor->Portals = MakePortalsAt({ FVector(0., 0., 0.), FVector(100., 0., 0.), FVector(200., 0., 0.), FVector(200.5, 0., 0.),
			FVector(200.5, 200., 0.) });
		FMassNavMeshShortPathFragment GapShortPath;
		GapShortPath.RequestShortPath(GapCorridor, /*InNavCorridorStartIndex*/0, /*InNumLeadingPoints*/0, /*InEndReachedDistance*/20.f,
			/*InUpdatePortalIndex*/3, /*InUpdatePointReachRadius*/0.f, /*InUpdatePointReachHeight*/20.f);
		AITEST_EQUAL("With the portals half a unit apart, the link start is expected to be the update point", (int32)GapShortPath.UpdatePointIndex, 3);
		AITEST_EQUAL("With the portals half a unit apart, the last segment into the link start is expected to be the walk's approach",
			UE::MassNavigation::GetLastSegmentStartIndex(GapShortPath, /*PointIndex*/3), 1);

		// They are kept when they are more than a unit apart on any axis, height too, as for a link start up a step, while still within a
		// unit of each other on each horizontal one, more than a unit apart in 2D.
		const TSharedPtr<FNavCorridor> StepCorridor = MakeShared<FNavCorridor>();
		StepCorridor->Portals = MakePortalsAt({ FVector(0., 0., 0.), FVector(100., 0., 0.), FVector(200., 0., 0.), FVector(200.8, 0.8, 5.),
			FVector(200.8, 200., 5.) });
		FMassNavMeshShortPathFragment StepShortPath;
		StepShortPath.RequestShortPath(StepCorridor, /*InNavCorridorStartIndex*/0, /*InNumLeadingPoints*/0, /*InEndReachedDistance*/20.f,
			/*InUpdatePortalIndex*/3, /*InUpdatePointReachRadius*/0.f, /*InUpdatePointReachHeight*/20.f);
		AITEST_EQUAL("With the portals at different heights, the link start is expected to be the update point", (int32)StepShortPath.UpdatePointIndex, 3);
		AITEST_EQUAL("With the portals at different heights, the last segment into the link start is expected to be the walk's approach",
			UE::MassNavigation::GetLastSegmentStartIndex(StepShortPath, /*PointIndex*/3), 1);

		const TSharedPtr<FNavCorridor> SameSpotCorridor = MakeShared<FNavCorridor>();
		SameSpotCorridor->Portals = MakePortalsAt({ FVector(0., 0., 0.), FVector(0., 0., 0.), FVector(0., 0., 0.) });
		FMassNavMeshShortPathFragment SameSpotShortPath;
		SameSpotShortPath.RequestShortPath(SameSpotCorridor, /*InNavCorridorStartIndex*/0, /*InNumLeadingPoints*/0, /*InEndReachedDistance*/20.f);
		AITEST_EQUAL("With every point at the same spot, the last segment is expected to start at the first point",
			UE::MassNavigation::GetLastSegmentStartIndex(SameSpotShortPath, /*PointIndex*/2), 0);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FUpdatePointReach_LastSegmentStart, "System.Mass.Navigation.NavMesh.UpdatePointReach.LastSegmentStart");

struct FUpdatePointReach_WayInSegmentStart : FAITestBase
{
	virtual bool InstantTest() override
	{
		// A walk along +X to (200, 0), then a link starting 5 units to its left, so the section boundary keeps both portals, with a segment
		// between them that belongs to neither section.
		const TSharedPtr<FNavCorridor> Corridor = MakeShared<FNavCorridor>();
		FMassNavMeshPathSection Sections[2];
		Sections[1].bIsNavLink = true;
		UE::MassNavigation::AppendSectionPortals(*Corridor, MakePortals(3), Sections[0], /*bStartsAtPreviousSectionEnd*/false);
		UE::MassNavigation::AppendSectionPortals(*Corridor, MakePortalsAt({ FVector(200., 5., 0.), FVector(200., 200., 0.) }), Sections[1],
			/*bStartsAtPreviousSectionEnd*/true);
		AITEST_EQUAL("The walk end and the link start 5 apart are expected to be kept as two portals", Corridor->Portals.Num(), 5);

		FMassNavMeshShortPathFragment ShortPath;
		ShortPath.RequestShortPath(Corridor, /*InNavCorridorStartIndex*/0, /*InNumLeadingPoints*/0, /*InEndReachedDistance*/20.f,
			/*InUpdatePortalIndex*/3, /*InUpdatePointReachRadius*/50.f, /*InUpdatePointReachHeight*/20.f, Sections);
		AITEST_EQUAL("The link start is expected to be the update point", (int32)ShortPath.UpdatePointIndex, 3);
		AITEST_TRUE("The two kept portals are expected to have no corridor between them", ShortPath.Points[2].bNoBoundaryToNext != 0);

		AITEST_EQUAL("The last segment into the link start is expected to be the joint of the two portals",
			UE::MassNavigation::GetLastSegmentStartIndex(ShortPath, /*PointIndex*/3), 2);
		AITEST_EQUAL("The way into the link start is expected to begin on the walk's approach, before the joint",
			UE::MassNavigation::GetWayInSegmentStartIndex(ShortPath, /*PointIndex*/3), 1);
		AITEST_EQUAL("Into the link end, the way in is expected to be the link itself",
			UE::MassNavigation::GetWayInSegmentStartIndex(ShortPath, /*PointIndex*/4), 3);

		// The agent on the walk's approach is on its way into the link start, so it counts within the acceptance radius there.
		const FVector NearLinkStart(190., 0., 0.);
		AITEST_TRUE("An agent on the walk's approach, within the reach radius, is expected to have reached the link start",
			UE::MassNavigation::GetUpdatePointReach(ShortPath, NearLinkStart, /*UpdatePointIndex*/3, /*ClosestSegmentIndex*/1,
				/*ClosestDistanceSquare*/0.f).bReached);
		AITEST_FALSE("An agent on an earlier segment is expected not to have reached the link start",
			UE::MassNavigation::GetUpdatePointReach(ShortPath, NearLinkStart, /*UpdatePointIndex*/3, /*ClosestSegmentIndex*/0,
				/*ClosestDistanceSquare*/0.f).bReached);

		// Where the walk and the link share their boundary portal, the way in is the last segment.
		const TSharedPtr<FNavCorridor> SharedCorridor = MakeShared<FNavCorridor>();
		FMassNavMeshPathSection SharedSections[2];
		SharedSections[1].bIsNavLink = true;
		UE::MassNavigation::AppendSectionPortals(*SharedCorridor, MakePortals(3), SharedSections[0], /*bStartsAtPreviousSectionEnd*/false);
		UE::MassNavigation::AppendSectionPortals(*SharedCorridor, MakePortals(2, 2. * PortalSpacing), SharedSections[1],
			/*bStartsAtPreviousSectionEnd*/true);
		AITEST_EQUAL("A walk and a link straight on are expected to share their boundary portal", SharedCorridor->Portals.Num(), 4);
		FMassNavMeshShortPathFragment SharedShortPath;
		SharedShortPath.RequestShortPath(SharedCorridor, /*InNavCorridorStartIndex*/0, /*InNumLeadingPoints*/0, /*InEndReachedDistance*/20.f,
			/*InUpdatePortalIndex*/2, /*InUpdatePointReachRadius*/50.f, /*InUpdatePointReachHeight*/20.f, SharedSections);
		AITEST_EQUAL("With a shared portal, the way into the link start is expected to be the last segment",
			UE::MassNavigation::GetWayInSegmentStartIndex(SharedShortPath, /*PointIndex*/2), 1);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FUpdatePointReach_WayInSegmentStart, "System.Mass.Navigation.NavMesh.UpdatePointReach.WayInSegmentStart");

struct FUpdatePointReach_ConsecutiveVerticalLinks : FAITestBase
{
	virtual bool InstantTest() override
	{
		// A walk to the bottom of a vertical link 200 units high, then a second one 10 units high from its top, at the same 2D position.
		const TSharedPtr<FNavCorridor> Corridor = MakeShared<FNavCorridor>();
		FMassNavMeshPathSection Sections[4];
		Sections[1].bIsNavLink = true;
		Sections[2].bIsNavLink = true;
		UE::MassNavigation::AppendSectionPortals(*Corridor, MakePortalsAt({ FVector(0., 0., 0.), FVector(100., 0., 0.) }), Sections[0],
			/*bStartsAtPreviousSectionEnd*/false);
		UE::MassNavigation::AppendSectionPortals(*Corridor, MakePortalsAt({ FVector(100., 0., 0.), FVector(100., 0., 200.) }), Sections[1],
			/*bStartsAtPreviousSectionEnd*/true);
		UE::MassNavigation::AppendSectionPortals(*Corridor, MakePortalsAt({ FVector(100., 0., 200.), FVector(100., 0., 210.) }), Sections[2],
			/*bStartsAtPreviousSectionEnd*/true);
		UE::MassNavigation::AppendSectionPortals(*Corridor, MakePortalsAt({ FVector(100., 0., 210.), FVector(200., 0., 210.) }), Sections[3],
			/*bStartsAtPreviousSectionEnd*/true);
		AITEST_EQUAL("The sections are expected to share their boundary portals", Corridor->Portals.Num(), 5);

		FMassNavMeshShortPathFragment ShortPath;
		ShortPath.RequestShortPath(Corridor, /*InNavCorridorStartIndex*/0, /*InNumLeadingPoints*/0, /*InEndReachedDistance*/20.f,
			/*InUpdatePortalIndex*/3, /*InUpdatePointReachRadius*/0.f, /*InUpdatePointReachHeight*/20.f, Sections);
		AITEST_EQUAL("The second link end is expected to be the update point", (int32)ShortPath.UpdatePointIndex, 3);

		const auto GetReach = [&ShortPath](const FVector& EntityLocation)
			{
				return UE::MassNavigation::GetUpdatePointReach(ShortPath, EntityLocation, /*UpdatePointIndex*/3, /*ClosestSegmentIndex*/2,
					/*ClosestDistanceSquare*/0.f);
			};
		AITEST_FALSE("An agent at the top of the first link is expected not to be at the end of the second",
			GetReach(FVector(100., 0., 200.)).bReached);
		AITEST_TRUE("An agent at the top of the second link is expected to be at its end", GetReach(FVector(100., 0., 209.)).bReached);
		AITEST_FALSE("An agent halfway up the second link is expected not to be at its end", GetReach(FVector(100., 0., 205.)).bReached);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FUpdatePointReach_ConsecutiveVerticalLinks, "System.Mass.Navigation.NavMesh.UpdatePointReach.ConsecutiveVerticalLinks");

struct FUpdatePointReach_PathEndLinkEndIn2D : FAITestBase
{
	virtual bool InstantTest() override
	{
		// A walk along +X, then a link along +X that ends the path, whose end is an update point the agent must reach.
		const TSharedPtr<FNavCorridor> Corridor = MakeShared<FNavCorridor>();
		FMassNavMeshPathSection Sections[2];
		Sections[1].bIsNavLink = true;
		UE::MassNavigation::AppendSectionPortals(*Corridor, MakePortalsAt({ FVector(0., 0., 0.), FVector(100., 0., 0.) }), Sections[0],
			/*bStartsAtPreviousSectionEnd*/false);
		UE::MassNavigation::AppendSectionPortals(*Corridor, MakePortalsAt({ FVector(100., 0., 0.), FVector(200., 0., 0.) }), Sections[1],
			/*bStartsAtPreviousSectionEnd*/true);

		FMassNavMeshShortPathFragment ShortPath;
		ShortPath.RequestShortPath(Corridor, /*InNavCorridorStartIndex*/0, /*InNumLeadingPoints*/0, /*InEndReachedDistance*/10.f,
			/*InUpdatePortalIndex*/2, /*InUpdatePointReachRadius*/0.f, /*InUpdatePointReachHeight*/20.f, Sections);
		AITEST_TRUE("The link end is expected to end the path and be reached by the agent itself",
			!ShortPath.bPartialResult && ShortPath.bAgentMustReachUpdatePoint && ShortPath.UpdatePointIndex == 2);

		const auto GetReach = [&ShortPath](const FVector& EntityLocation)
			{
				return UE::MassNavigation::GetUpdatePointReach(ShortPath, EntityLocation, /*UpdatePointIndex*/2, /*ClosestSegmentIndex*/1,
					/*ClosestDistanceSquare*/0.f);
			};
		// About 9 units away in 2D and 15 in height, so about 18 away in 3D, further than the end distance.
		AITEST_TRUE("An agent within the end distance of the link end in 2D, and within the reach height, is expected to have arrived",
			GetReach(FVector(193., 6., 15.)).bReached);
		AITEST_FALSE("An agent further than the end distance in 2D is expected not to have arrived", GetReach(FVector(185., 6., 0.)).bReached);
		AITEST_FALSE("An agent outside the reach height is expected not to have arrived", GetReach(FVector(198., 0., 30.)).bReached);
		AITEST_TRUE("An agent outside the reach height is still expected to be at the link end in 2D, to stop there",
			GetReach(FVector(198., 0., 30.)).bAgentAtUpdatePoint2D);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FUpdatePointReach_PathEndLinkEndIn2D, "System.Mass.Navigation.NavMesh.UpdatePointReach.PathEndLinkEndIn2D");

//----------------------------------------------------------------------//
// UE::MassNavigation::HasReachedEndOfPath
//----------------------------------------------------------------------//

struct FEndOfPath_WithoutNavLinks : FAITestBase
{
	virtual bool InstantTest() override
	{
		FMassNavMeshShortPathFragment ShortPath;
		ShortPath.RequestShortPath(MakeCorridor(4), /*InNavCorridorStartIndex*/0, /*InNumLeadingPoints*/0, /*InEndReachedDistance*/20.f);
		const uint8 EndPointIndex = ShortPath.UpdatePointIndex;
		ShortPath.MoveTargetProgressDistance = ShortPath.Points[EndPointIndex].Distance.Get();
		const double EndX = 3. * PortalSpacing;

		// Held up short of a shared destination, e.g. in a crowd, its tracked progress can be anywhere behind.
		ShortPath.EntityProgressDistance = 0.f;
		AITEST_TRUE("An agent within the end distance of the end of a path without nav links is expected to have reached it",
			UE::MassNavigation::HasReachedEndOfPath(ShortPath, FVector(EndX - 15., 0., 0.), EndPointIndex));
		AITEST_FALSE("An agent further than the end distance from the end is expected not to have reached it",
			UE::MassNavigation::HasReachedEndOfPath(ShortPath, FVector(EndX - 50., 0., 0.), EndPointIndex));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FEndOfPath_WithoutNavLinks, "System.Mass.Navigation.NavMesh.EndOfPath.WithoutNavLinks");

struct FEndOfPath_ShortFinalSegment : FAITestBase
{
	virtual bool InstantTest() override
	{
		// A walk along +X, then a final segment off to the side, shorter than the end distance.
		const FVector Corner(100., 0., 0.);
		const FVector End(100., 15., 0.);
		const TSharedPtr<FNavCorridor> Corridor = MakeShared<FNavCorridor>();
		Corridor->Portals = MakePortalsAt({ FVector(0., 0., 0.), Corner, End });

		FMassNavMeshShortPathFragment ShortPath;
		ShortPath.RequestShortPath(Corridor, /*InNavCorridorStartIndex*/0, /*InNumLeadingPoints*/0, /*InEndReachedDistance*/20.f);
		const uint8 EndPointIndex = ShortPath.UpdatePointIndex;
		ShortPath.MoveTargetProgressDistance = ShortPath.Points[EndPointIndex].Distance.Get();

		// Any point projects past the finish line of a final segment that short, so only the agent's own progress tells.
		ShortPath.EntityProgressDistance = 0.f;
		AITEST_FALSE("An agent behind, at the start of the path, is expected not to have reached the end",
			UE::MassNavigation::HasReachedEndOfPath(ShortPath, FVector(0., 0., 0.), EndPointIndex));

		ShortPath.EntityProgressDistance = ShortPath.Points[EndPointIndex - 1].Distance.Get() + 10.f;
		AITEST_TRUE("An agent on the final segment, past its finish line far to the side, is expected to have reached the end",
			UE::MassNavigation::HasReachedEndOfPath(ShortPath, FVector(130., 10., 0.), EndPointIndex));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FEndOfPath_ShortFinalSegment, "System.Mass.Navigation.NavMesh.EndOfPath.ShortFinalSegment");

struct FEndOfPath_ShortFinalNavLink : FAITestBase
{
	virtual bool InstantTest() override
	{
		// A walk along +X followed by a 10 unit link at the end of the path, shorter than the end distance.
		const double LinkStartX = 2. * PortalSpacing;
		const double LinkEndX = LinkStartX + 10.;
		TArray<FNavCorridorPortal> LinkPortals = MakePortals(2, LinkStartX);
		LinkPortals[1].Location.X = LinkEndX;
		LinkPortals[1].Left.X = LinkEndX;
		LinkPortals[1].Right.X = LinkEndX;

		FNavCorridor PathCorridor;
		FMassNavMeshPathSection Sections[2];
		Sections[1].bIsNavLink = true;
		UE::MassNavigation::AppendSectionPortals(PathCorridor, MakePortals(3), Sections[0], /*bStartsAtPreviousSectionEnd*/false);
		UE::MassNavigation::AppendSectionPortals(PathCorridor, LinkPortals, Sections[1], /*bStartsAtPreviousSectionEnd*/true);

		FMassNavMeshShortPathFragment ShortPath;
		ShortPath.RequestShortPath(MakeShared<FNavCorridor>(PathCorridor), /*InNavCorridorStartIndex*/0, /*InNumLeadingPoints*/0,
			/*InEndReachedDistance*/20.f, /*InUpdatePortalIndex*/INDEX_NONE, /*InUpdatePointReachRadius*/0.f,
			/*InUpdatePointReachHeight*/UE_BIG_NUMBER, Sections);
		const uint8 EndPointIndex = ShortPath.UpdatePointIndex;
		ShortPath.MoveTargetProgressDistance = ShortPath.Points[EndPointIndex].Distance.Get();

		ShortPath.EntityProgressDistance = ShortPath.Points[EndPointIndex - 1].Distance.Get();
		AITEST_FALSE("An agent at the start of a short final link is expected not to have crossed it",
			UE::MassNavigation::HasReachedEndOfPath(ShortPath, FVector(LinkStartX, 0., 0.), EndPointIndex));

		ShortPath.EntityProgressDistance = ShortPath.Points[EndPointIndex].Distance.Get() - 2.f;
		AITEST_TRUE("An agent near the end of a short final link is expected to have reached the end of the path",
			UE::MassNavigation::HasReachedEndOfPath(ShortPath, FVector(LinkEndX - 2., 0., 0.), EndPointIndex));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FEndOfPath_ShortFinalNavLink, "System.Mass.Navigation.NavMesh.EndOfPath.ShortFinalNavLink");

struct FEndOfPath_ShortFinalWalkAfterNavLink : FAITestBase
{
	virtual bool InstantTest() override
	{
		// A walk along +X, a link along +X, then a 15 unit walk off to the side from the link end, shorter than the end distance.
		const FVector LinkStart(200., 0., 0.);
		const FVector LinkEnd(300., 0., 0.);
		const FVector End(300., 15., 0.);
		FMassNavMeshPathSection Sections[3];
		const TSharedPtr<FNavCorridor> Corridor = MakeWalkLinkWalkCorridor({ FVector(0., 0., 0.), FVector(100., 0., 0.), LinkStart },
			{ LinkStart, LinkEnd }, { LinkEnd, End }, Sections);

		FMassNavMeshShortPathFragment ShortPath;
		ShortPath.RequestShortPath(Corridor, /*InNavCorridorStartIndex*/0, /*InNumLeadingPoints*/0, /*InEndReachedDistance*/20.f,
			/*InUpdatePortalIndex*/INDEX_NONE, /*InUpdatePointReachRadius*/0.f, /*InUpdatePointReachHeight*/UE_BIG_NUMBER, Sections);
		const uint8 EndPointIndex = ShortPath.UpdatePointIndex;
		AITEST_TRUE("The short path is expected to end at the end of the path", ShortPath.Points[EndPointIndex].Position.Equals(End));
		ShortPath.MoveTargetProgressDistance = ShortPath.Points[EndPointIndex].Distance.Get();

		// Held up at the link end, e.g. in a crowd at a shared destination.
		ShortPath.EntityProgressDistance = ShortPath.Points[EndPointIndex].Distance.Get() - 15.f;
		AITEST_TRUE("An agent at the link end, within the end distance of the end of a short final walk, is expected to have reached it",
			UE::MassNavigation::HasReachedEndOfPath(ShortPath, LinkEnd, EndPointIndex));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FEndOfPath_ShortFinalWalkAfterNavLink, "System.Mass.Navigation.NavMesh.EndOfPath.ShortFinalWalkAfterNavLink");

struct FEndOfPath_EndNearNavLinkStart : FAITestBase
{
	virtual bool InstantTest() override
	{
		// A walk along +X, a 10 unit link along +X, e.g. across a thin wall, then a short walk to an end within the end distance of the
		// link start.
		const FVector LinkStart(200., 0., 0.);
		const FVector LinkEnd(210., 0., 0.);
		const FVector End(215., 12., 0.);
		FMassNavMeshPathSection Sections[3];
		const TSharedPtr<FNavCorridor> Corridor = MakeWalkLinkWalkCorridor({ FVector(0., 0., 0.), FVector(100., 0., 0.), LinkStart },
			{ LinkStart, LinkEnd }, { LinkEnd, End }, Sections);

		FMassNavMeshShortPathFragment ShortPath;
		ShortPath.RequestShortPath(Corridor, /*InNavCorridorStartIndex*/0, /*InNumLeadingPoints*/0, /*InEndReachedDistance*/20.f,
			/*InUpdatePortalIndex*/INDEX_NONE, /*InUpdatePointReachRadius*/0.f, /*InUpdatePointReachHeight*/UE_BIG_NUMBER, Sections);
		const uint8 EndPointIndex = ShortPath.UpdatePointIndex;
		AITEST_TRUE("The short path is expected to end at the end of the path", ShortPath.Points[EndPointIndex].Position.Equals(End));
		AITEST_TRUE("The link end is expected to be the last nav link end",
			ShortPath.Points[ShortPath.LastNavLinkEndPointIndex].Position.Equals(LinkEnd));
		ShortPath.MoveTargetProgressDistance = ShortPath.Points[EndPointIndex].Distance.Get();

		ShortPath.EntityProgressDistance = ShortPath.Points[ShortPath.LastNavLinkEndPointIndex - 1].Distance.Get();
		AITEST_FALSE("An agent at the link start, within the end distance of the end, is expected not to have reached it",
			UE::MassNavigation::HasReachedEndOfPath(ShortPath, LinkStart, EndPointIndex));

		ShortPath.EntityProgressDistance = ShortPath.Points[ShortPath.LastNavLinkEndPointIndex].Distance.Get();
		AITEST_TRUE("An agent at the link end, within the end distance of the end, is expected to have reached it",
			UE::MassNavigation::HasReachedEndOfPath(ShortPath, LinkEnd, EndPointIndex));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FEndOfPath_EndNearNavLinkStart, "System.Mass.Navigation.NavMesh.EndOfPath.EndNearNavLinkStart");

struct FEndOfPath_ComesBackAfterNavLinkOffShortPath : FAITestBase
{
	virtual bool InstantTest() override
	{
		// A walk and a link along +X, then a walk that goes on along +X and comes back next to itself, with the short path starting past
		// the link.
		const FVector LinkStart(100., 0., 0.);
		const FVector LinkEnd(200., 0., 0.);
		const FVector ShortPathStart(300., 0., 0.);
		const FVector End(300., 15., 0.);
		FMassNavMeshPathSection Sections[3];
		const TSharedPtr<FNavCorridor> Corridor = MakeWalkLinkWalkCorridor({ FVector(0., 0., 0.), LinkStart }, { LinkStart, LinkEnd },
			{ LinkEnd, ShortPathStart, FVector(400., 0., 0.), FVector(400., 15., 0.), End }, Sections);
		const int32 ShortPathStartIndex = Corridor->Portals.IndexOfByPredicate([&ShortPathStart](const FNavCorridorPortal& Portal)
			{
				return Portal.Location.Equals(ShortPathStart);
			});
		AITEST_NOT_EQUAL("The short path start is expected to be on the corridor", ShortPathStartIndex, (int32)INDEX_NONE);

		FMassNavMeshShortPathFragment ShortPath;
		ShortPath.RequestShortPath(Corridor, ShortPathStartIndex, /*InNumLeadingPoints*/0, /*InEndReachedDistance*/20.f,
			/*InUpdatePortalIndex*/INDEX_NONE, /*InUpdatePointReachRadius*/0.f, /*InUpdatePointReachHeight*/UE_BIG_NUMBER, Sections);
		AITEST_TRUE("The path is expected to have a nav link", ShortPath.bPathHasNavLink != 0);
		const uint8 EndPointIndex = ShortPath.UpdatePointIndex;
		ShortPath.MoveTargetProgressDistance = ShortPath.Points[EndPointIndex].Distance.Get();

		ShortPath.EntityProgressDistance = 0.f;
		AITEST_FALSE("An agent next to the end on the earlier pass is expected not to have reached it",
			UE::MassNavigation::HasReachedEndOfPath(ShortPath, ShortPathStart, EndPointIndex));

		ShortPath.EntityProgressDistance = ShortPath.Points[EndPointIndex].Distance.Get() - 5.f;
		AITEST_TRUE("An agent near the end after coming back is expected to have reached it",
			UE::MassNavigation::HasReachedEndOfPath(ShortPath, End + FVector(5., 0., 0.), EndPointIndex));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FEndOfPath_ComesBackAfterNavLinkOffShortPath, "System.Mass.Navigation.NavMesh.EndOfPath.ComesBackAfterNavLinkOffShortPath");

struct FEndOfPath_ShortHairpinAfterNavLink : FAITestBase
{
	virtual bool InstantTest() override
	{
		// A link along +X, then a hairpin shorter than twice the end distance, with the short path starting past the link.
		const FVector ShortPathStart(0., 0., 0.);
		const FVector End(0., 10., 0.);
		FMassNavMeshPathSection Sections[3];
		const TSharedPtr<FNavCorridor> Corridor = MakeWalkLinkWalkCorridor({ FVector(-200., 0., 0.), FVector(-100., 0., 0.) },
			{ FVector(-100., 0., 0.), ShortPathStart }, { ShortPathStart, FVector(15., 0., 0.), End }, Sections);
		const int32 ShortPathStartIndex = Sections[2].StartPortalIndex;
		AITEST_TRUE("The short path start is expected to start the last walk",
			Corridor->Portals[ShortPathStartIndex].Location.Equals(ShortPathStart));

		FMassNavMeshShortPathFragment ShortPath;
		ShortPath.RequestShortPath(Corridor, ShortPathStartIndex, /*InNumLeadingPoints*/0, /*InEndReachedDistance*/20.f,
			/*InUpdatePortalIndex*/INDEX_NONE, /*InUpdatePointReachRadius*/0.f, /*InUpdatePointReachHeight*/UE_BIG_NUMBER, Sections);
		const uint8 EndPointIndex = ShortPath.UpdatePointIndex;
		ShortPath.MoveTargetProgressDistance = ShortPath.Points[EndPointIndex].Distance.Get();

		ShortPath.EntityProgressDistance = 0.f;
		AITEST_FALSE("An agent at the start of the hairpin, within the end distance of the end, is expected not to have reached it",
			UE::MassNavigation::HasReachedEndOfPath(ShortPath, ShortPathStart, EndPointIndex));

		ShortPath.EntityProgressDistance = ShortPath.Points[EndPointIndex].Distance.Get() - 2.f;
		AITEST_TRUE("An agent near the end after the hairpin is expected to have reached it",
			UE::MassNavigation::HasReachedEndOfPath(ShortPath, FVector(2., 9., 0.), EndPointIndex));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FEndOfPath_ShortHairpinAfterNavLink, "System.Mass.Navigation.NavMesh.EndOfPath.ShortHairpinAfterNavLink");

struct FEndOfPath_EndNearEarlierPart : FAITestBase
{
	virtual bool InstantTest() override
	{
		constexpr float EndReachedDistance = 20.f;
		AITEST_FALSE("An end a right angle turn away is expected not to be near an earlier part of the path",
			UE::MassNavigation::IsPathEndNearEarlierPart(MakePortalsAt({ FVector(-100., 0., 0.), FVector(0., 0., 0.), FVector(0., 15., 0.) }),
				EndReachedDistance));
		// The point of the segment before the turn closest to the end is only a little further along the path, but one further back is
		// still within the end distance and a lot further along the path.
		AITEST_TRUE("An end a turn of more than a right angle away is expected to be near an earlier part of the path",
			UE::MassNavigation::IsPathEndNearEarlierPart(MakePortalsAt({ FVector(-100., 0., 0.), FVector(0., 0., 0.), FVector(-2.6, 14.77, 0.) }),
				EndReachedDistance));
		AITEST_FALSE("A straight path is expected not to come back near its end",
			UE::MassNavigation::IsPathEndNearEarlierPart(MakePortalsAt({ FVector(0., 0., 0.), FVector(100., 0., 0.), FVector(110., 0., 0.) }),
				EndReachedDistance));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FEndOfPath_EndNearEarlierPart, "System.Mass.Navigation.NavMesh.EndOfPath.EndNearEarlierPart");

} // UE::Mass::Navigation::NavMesh::Tests
