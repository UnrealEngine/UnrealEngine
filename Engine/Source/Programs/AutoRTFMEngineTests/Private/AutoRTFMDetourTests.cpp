// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AutoRTFMNavigationTestUtils.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_RECAST

namespace UE::AutoRTFMNavigationTests
{
class FVirtualFilter : public dtQueryFilter
{
public:
	FVirtualFilter() : dtQueryFilter(true)
	{
	}

protected:
	virtual bool passVirtualFilter(dtPolyRef Reference, const dtMeshTile* Tile,
		const dtPoly* Polygon) const override
	{
		return Polygon->getArea() != 1 && passInlineFilter(Reference, Tile, Polygon);
	}

	virtual dtReal getVirtualCost(const dtReal* Start, const dtReal* End,
		dtPolyRef PreviousReference, const dtMeshTile* PreviousTile, const dtPoly* PreviousPolygon,
		dtPolyRef CurrentReference, const dtMeshTile* CurrentTile, const dtPoly* CurrentPolygon,
		dtPolyRef NextReference, const dtMeshTile* NextTile, const dtPoly* NextPolygon) const override
	{
		return 2 * getInlineCost(Start, End, PreviousReference, PreviousTile, PreviousPolygon,
			CurrentReference, CurrentTile, CurrentPolygon, NextReference, NextTile, NextPolygon);
	}
};

struct FLinkFilter : public dtQuerySpecialLinkFilter
{
	virtual bool isLinkAllowed(unsigned long long UserId) const override
	{
		return UserId != 1;
	}
};

enum class EDetourCase
{
	Full, Partial, NoPath, CostLimit, AreaCosts, VirtualFilter, Link, LinkFilter, SmallPool
};

void TestDetour(EDetourCase Case)
{
	FDetourFixture Fixture;
	REQUIRE(Fixture.bIsReady);
	REQUIRE(Fixture.Mesh.getTileAt(0, 0, 0));
	dtQueryFilter DefaultFilter(false);
	FVirtualFilter VirtualFilter;
	FLinkFilter LinkFilter;
	if (Case == EDetourCase::AreaCosts)
	{
		DefaultFilter.setAreaCost(0, 3);
		DefaultFilter.setAreaCost(1, 20);
	}

	const dtQueryFilter& Filter = Case == EDetourCase::VirtualFilter ?
		static_cast<const dtQueryFilter&>(VirtualFilter) : DefaultFilter;
	const bool bLink = Case == EDetourCase::Link || Case == EDetourCase::LinkFilter;
	const int32 EndColumn = bLink ? 7 : Case == EDetourCase::Partial ? 9 : 4;
	const dtPolyRef EndReference = Case == EDetourCase::NoPath ? 0 : Fixture.GetReference(EndColumn, 1);
	const dtReal CostLimit = Case == EDetourCase::CostLimit ? 0.25 : DT_UNWALKABLE_POLY_COST;
	const int32 MaxNodes = Case == EDetourCase::SmallPool ? 4 : 64;
	dtQuerySpecialLinkFilter* const SpecialFilter = Case == EDetourCase::LinkFilter ? &LinkFilter : nullptr;
	dtNavMeshQuery Query;
	REQUIRE(dtStatusSucceed(Query.init(&Fixture.Mesh, MaxNodes, SpecialFilter)));
	Query.setRequireNavigableEndLocation(true);
	const auto Run = [&Fixture, &Query, &Filter, EndReference, EndColumn, CostLimit]
	{
		return RunQuery(Fixture, Query, Filter, EndReference, EndColumn + 0.5, CostLimit);
	};
	const FDetourResult Baseline = Run();
	if (Case == EDetourCase::AreaCosts || Case == EDetourCase::VirtualFilter)
	{
		dtQueryFilter UnweightedFilter(false);
		const FDetourResult Unweighted = RunQuery(Fixture, Query, UnweightedFilter,
			EndReference, EndColumn + 0.5, CostLimit);
		CHECK(Baseline.TotalCost > Unweighted.TotalCost);
	}
	if (Case == EDetourCase::AreaCosts)
	{
		dtQueryFilter AreaZeroOnlyFilter(false);
		AreaZeroOnlyFilter.setAreaCost(0, 3);
		const FDetourResult AreaZeroOnly = RunQuery(Fixture, Query, AreaZeroOnlyFilter,
			EndReference, EndColumn + 0.5, CostLimit);
		CHECK(Baseline.TotalCost > AreaZeroOnly.TotalCost);
	}

	REQUIRE(dtStatusSucceed(Baseline.NearestStatus));
	if (Case == EDetourCase::VirtualFilter)
	{
		for (const dtPolyRef Reference : Baseline.Corridor)
		{
			const dtMeshTile* Tile = nullptr;
			const dtPoly* Polygon = nullptr;
			REQUIRE(dtStatusSucceed(Fixture.Mesh.getTileAndPolyByRef(Reference, &Tile, &Polygon)));
			CHECK(Polygon->getArea() != 1);
		}
	}

	CHECK(Baseline.NearestReference == Fixture.GetReference(0, 1));
	CHECK(Baseline.ProjectedPoint[1] == -1);
	if (Case == EDetourCase::NoPath)
	{
		CHECK(dtStatusFailed(Baseline.PathStatus));
		CHECK(Baseline.Corridor.IsEmpty());
	}
	else
	{
		REQUIRE(dtStatusSucceed(Baseline.PathStatus));
		REQUIRE(!Baseline.Corridor.IsEmpty());
		const bool bPartial = Case == EDetourCase::Partial || Case == EDetourCase::CostLimit
			|| Case == EDetourCase::LinkFilter || Case == EDetourCase::SmallPool;
		CHECK(dtStatusDetail(Baseline.PathStatus, DT_PARTIAL_RESULT) == bPartial);
		CHECK((Baseline.Corridor.Last() == EndReference) == !bPartial);
		CHECK(dtStatusSucceed(Baseline.StraightStatus));
		if (Case == EDetourCase::SmallPool)
		{
			CHECK(dtStatusDetail(Baseline.PathStatus, DT_OUT_OF_NODES));
		}

		if (Case == EDetourCase::Link)
		{
			CHECK(Baseline.PointFlags.Contains(DT_STRAIGHTPATH_OFFMESH_CONNECTION));
		}
	}

	CheckTransactions(Run, Fixture.Mesh, &Query);
	const auto RunOwned = [&Fixture, &Filter, MaxNodes, SpecialFilter,
		EndReference, EndColumn, CostLimit]
	{
		dtNavMeshQuery OwnedQuery;
		const dtStatus InitStatus = OwnedQuery.init(&Fixture.Mesh, MaxNodes, SpecialFilter);
		CHECK(dtStatusSucceed(InitStatus));
		if (dtStatusFailed(InitStatus))
		{
			return FDetourResult{};
		}
		OwnedQuery.setRequireNavigableEndLocation(true);
		return RunQuery(Fixture, OwnedQuery, Filter, EndReference, EndColumn + 0.5, CostLimit);
	};
	CheckTransactions(RunOwned, Fixture.Mesh, nullptr);
}
}

#define AUTORTFM_DETOUR_TEST(Name) \
	TEST_CASE_NAMED(FAutoRTFMDetour##Name, "AutoRTFM.Navigation.Detour." #Name, \
		"[EngineFilter][ProgramContext][CommandletContext]") \
	{ \
		UE::AutoRTFMNavigationTests::TestDetour(UE::AutoRTFMNavigationTests::EDetourCase::Name); \
	}

AUTORTFM_DETOUR_TEST(Full)
AUTORTFM_DETOUR_TEST(Partial)
AUTORTFM_DETOUR_TEST(NoPath)
AUTORTFM_DETOUR_TEST(CostLimit)
AUTORTFM_DETOUR_TEST(AreaCosts)
AUTORTFM_DETOUR_TEST(VirtualFilter)
AUTORTFM_DETOUR_TEST(Link)
AUTORTFM_DETOUR_TEST(LinkFilter)
AUTORTFM_DETOUR_TEST(SmallPool)

#undef AUTORTFM_DETOUR_TEST

#endif

