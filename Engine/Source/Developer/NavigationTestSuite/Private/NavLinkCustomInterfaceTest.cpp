// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationTestTypes.h"
#include "AI/Navigation/NavigationTypes.h"
#include "NavAreas/NavArea_Null.h"
#include "NavLinkCustomInterface.h"

#define LOCTEXT_NAMESPACE "NavigationTest"

namespace FNavLinkCustomInterfaceTest
{

const FVector LegacyLeft(100., 0., 0.);
const FVector LegacyRight(-100., 0., 0.);

const FVector SegmentLeftStart(100., -50., 0.);
const FVector SegmentLeftEnd(100., 50., 0.);
const FVector SegmentRightStart(-100., -50., 0.);
const FVector SegmentRightEnd(-100., 50., 0.);

const FNavLinkId TestLinkId(1234);
constexpr int32 TestAgentIndex = 1;

PRAGMA_DISABLE_DEPRECATION_WARNINGS
/** Custom link only implementing the deprecated GetLinkData, as custom links written before GetLinkGeometry. */
class FLegacyPointLink final : public INavLinkCustomInterface
{
public:
	virtual void GetLinkData(FVector& LeftPt, FVector& RightPt, ENavLinkDirection::Type& Direction) const override
	{
		LeftPt = LegacyLeft;
		RightPt = LegacyRight;
		Direction = ENavLinkDirection::LeftToRight;
	}
};
PRAGMA_ENABLE_DEPRECATION_WARNINGS

/** Custom link not providing any link data, as a custom link not representing a single link. */
class FNoDataLink final : public INavLinkCustomInterface
{
};

/** Custom link providing a segment link and the data common to all links. */
class FSegmentLink final : public INavLinkCustomInterface
{
public:
	virtual void GetLinkGeometry(FNavLinkGeometry& OutGeometry) const override
	{
		OutGeometry.LeftPt = SegmentLeftStart;
		OutGeometry.RightPt = SegmentRightStart;
		OutGeometry.Direction = ENavLinkDirection::RightToLeft;
		OutGeometry.SegmentEndPoints = FNavLinkGeometry::FSegmentEndPoints{ SegmentLeftEnd, SegmentRightEnd };
	}

	virtual void GetSupportedAgents(FNavAgentSelector& OutSupportedAgents) const override
	{
		OutSupportedAgents.Empty();
		OutSupportedAgents.Set(TestAgentIndex);
	}

	virtual TSubclassOf<UNavArea> GetLinkAreaClass() const override
	{
		return UNavArea_Null::StaticClass();
	}

	virtual FNavLinkId GetId() const override
	{
		return TestLinkId;
	}
};

//----------------------------------------------------------------------//
// GetLinkGeometry: default implementation returns a point link from the deprecated GetLinkData
//----------------------------------------------------------------------//
struct FCustomLink_LegacyGetLinkData : FNavigationTestBase
{
	virtual bool InstantTest() override
	{
		const FLegacyPointLink CustomLink;
		FNavLinkGeometry Geometry;
		CustomLink.GetLinkGeometry(Geometry);

		AITEST_EQUAL("Left point should come from GetLinkData", Geometry.LeftPt, LegacyLeft);
		AITEST_EQUAL("Right point should come from GetLinkData", Geometry.RightPt, LegacyRight);
		AITEST_TRUE("Direction should come from GetLinkData", Geometry.Direction == ENavLinkDirection::LeftToRight);
		AITEST_FALSE("Legacy custom link should not set the segment end points", Geometry.SegmentEndPoints.IsSet());

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FCustomLink_LegacyGetLinkData, "System.Navigation.CustomLink.GetLinkGeometry.LegacyGetLinkData");

//----------------------------------------------------------------------//
// GetLinkGeometry: default implementation leaves the geometry untouched when GetLinkData provides nothing
//----------------------------------------------------------------------//
struct FCustomLink_NoDataLeavesGeometryUntouched : FNavigationTestBase
{
	virtual bool InstantTest() override
	{
		const FNoDataLink CustomLink;
		FNavLinkGeometry Geometry;
		Geometry.LeftPt = FNavigationSystem::InvalidLocation;
		Geometry.RightPt = FNavigationSystem::InvalidLocation;
		Geometry.Direction = ENavLinkDirection::RightToLeft;
		CustomLink.GetLinkGeometry(Geometry);

		AITEST_FALSE("Left point should be left untouched", FNavigationSystem::IsValidLocation(Geometry.LeftPt));
		AITEST_FALSE("Right point should be left untouched", FNavigationSystem::IsValidLocation(Geometry.RightPt));
		AITEST_TRUE("Direction should be left untouched", Geometry.Direction == ENavLinkDirection::RightToLeft);
		AITEST_FALSE("Segment end points should be left untouched", Geometry.SegmentEndPoints.IsSet());

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FCustomLink_NoDataLeavesGeometryUntouched, "System.Navigation.CustomLink.GetLinkGeometry.NoDataLeavesGeometryUntouched");

//----------------------------------------------------------------------//
// GetVariantModifier: a custom link without segment ends is exported as a point link
//----------------------------------------------------------------------//
struct FCustomLink_VariantModifierPointLink : FNavigationTestBase
{
	virtual bool InstantTest() override
	{
		const FLegacyPointLink CustomLink;
		const FNavigationLinkVariant LinkMod = INavLinkCustomInterface::GetVariantModifier(&CustomLink);

		const FNavigationLink* PointLink = LinkMod.TryGet<FNavigationLink>();
		AITEST_NOT_NULL("Modifier should be a point link", PointLink);
		AITEST_EQUAL("Point link left should be kept", PointLink->Left, LegacyLeft);
		AITEST_EQUAL("Point link right should be kept", PointLink->Right, LegacyRight);
		AITEST_TRUE("Point link direction should be kept", PointLink->Direction == ENavLinkDirection::LeftToRight);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FCustomLink_VariantModifierPointLink, "System.Navigation.CustomLink.GetVariantModifier.PointLink");

//----------------------------------------------------------------------//
// GetVariantModifier: keeps the link geometry and fills the area, link id and supported agents
//----------------------------------------------------------------------//
struct FCustomLink_VariantModifierFillsCommonData : FNavigationTestBase
{
	virtual bool InstantTest() override
	{
		const FSegmentLink CustomLink;
		const FNavigationLinkVariant LinkMod = INavLinkCustomInterface::GetVariantModifier(&CustomLink);

		const FNavigationSegmentLink* SegmentLink = LinkMod.TryGet<FNavigationSegmentLink>();
		AITEST_NOT_NULL("Modifier should be a segment link", SegmentLink);
		AITEST_EQUAL("Segment link left start should be kept", SegmentLink->LeftStart, SegmentLeftStart);
		AITEST_EQUAL("Segment link left end should be kept", SegmentLink->LeftEnd, SegmentLeftEnd);
		AITEST_EQUAL("Segment link right start should be kept", SegmentLink->RightStart, SegmentRightStart);
		AITEST_EQUAL("Segment link right end should be kept", SegmentLink->RightEnd, SegmentRightEnd);
		AITEST_TRUE("Segment link direction should be kept", SegmentLink->Direction == ENavLinkDirection::RightToLeft);
		AITEST_TRUE("Segment link area should come from GetLinkAreaClass", SegmentLink->GetAreaClass() == UNavArea_Null::StaticClass());
		AITEST_TRUE("Segment link id should come from GetId", SegmentLink->NavLinkId == TestLinkId);
		AITEST_TRUE("Segment link should support the agent from GetSupportedAgents", SegmentLink->SupportedAgents.Contains(TestAgentIndex));
		AITEST_FALSE("Segment link should not support other agents", SegmentLink->SupportedAgents.Contains(0));

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FCustomLink_VariantModifierFillsCommonData, "System.Navigation.CustomLink.GetVariantModifier.FillsCommonData");

//----------------------------------------------------------------------//
// GetModifier (deprecated): converts a segment link to a point link between the start of both segments
//----------------------------------------------------------------------//
struct FCustomLink_DeprecatedGetModifierConvertsSegment : FNavigationTestBase
{
	virtual bool InstantTest() override
	{
		const FSegmentLink CustomLink;
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		const FNavigationLink PointLink = INavLinkCustomInterface::GetModifier(&CustomLink);
		PRAGMA_ENABLE_DEPRECATION_WARNINGS

		AITEST_EQUAL("Point link left should be the start of the left segment", PointLink.Left, SegmentLeftStart);
		AITEST_EQUAL("Point link right should be the start of the right segment", PointLink.Right, SegmentRightStart);
		AITEST_TRUE("Point link direction should be kept", PointLink.Direction == ENavLinkDirection::RightToLeft);
		AITEST_TRUE("Point link id should be kept", PointLink.NavLinkId == TestLinkId);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FCustomLink_DeprecatedGetModifierConvertsSegment, "System.Navigation.CustomLink.GetModifier.ConvertsSegment");

} // namespace FNavLinkCustomInterfaceTest

#undef LOCTEXT_NAMESPACE
