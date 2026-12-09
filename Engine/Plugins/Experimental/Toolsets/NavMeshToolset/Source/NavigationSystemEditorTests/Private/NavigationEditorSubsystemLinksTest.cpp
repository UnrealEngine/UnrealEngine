// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR

#include <limits>

#include "AbstractNavData.h"
#include "AI/Navigation/NavLinkDefinition.h"
#include "AI/NavigationModifier.h"
#include "AI/NavigationSystemBase.h"
#include "Components/BoxComponent.h"
#include "Detour/DetourNavMesh.h"
#include "Engine/CollisionProfile.h"
#include "Engine/World.h"
#include "NavAreas/NavArea_Default.h"
#include "Navigation/NavLinkProxy.h"
#include "NavigationEditorTestEnvironment.h"
#include "NavigationScriptingTestUtils.h"
#include "NavigationSystem.h"
#include "NavigationSystemTypes.h"
#include "Scripting/NavigationEditorSubsystem.h"

using UE::Navigation::NavMeshTestUtils::FNavMeshTestEnvironment;
using UE::Navigation::ScriptingTestUtils::CaptureScriptError;
using UE::Navigation::ScriptingTestUtils::FScopedBlankWorld;
using UE::Navigation::ScriptingTestUtils::RunPython;
using UE::Navigation::ScriptingTestUtils::TickDeltaSeconds;

namespace UE::NavigationEditor::LinksTest
{

// Each end of a test link lies this far from the tile border between its two ends.
constexpr double EndOffsetFromBorder = 150.0;

// The Y of the three test links' rows: clear of the environment's obstacles, at least 1200 apart, and off the tile borders along Y
// of the default tile size, so both ends of a link share a tile row.
constexpr int32 NumLinkRows = 3;
constexpr double LinkRowsY[NumLinkRows] = { -1500.0, 300.0, 1500.0 };

// How far a record's Left or Right may lie from the authored point it was built from.
constexpr double PositionTolerance = 1.0;

struct FAuthoredLink
{
	FVector Left = FVector::ZeroVector;
	FVector Right = FVector::ZeroVector;
	ENavLinkDirection::Type Direction = ENavLinkDirection::BothWays;
};

// The link as the registered link processor bakes it for Owner; processors swap the ends of a RightToLeft link, and some also
// rewrite its direction.
FAuthoredLink ToBaked(FAutomationTestBase& Test, const AActor& Owner, const FAuthoredLink& Authored)
{
	FNavigationLink Link(Authored.Left, Authored.Right);
	Link.Direction = Authored.Direction;
	FCompositeNavModifier Modifier;
	NavigationHelper::ProcessNavLinkAndAppend(&Modifier, NavigationHelper::FNavLinkOwnerData(Owner), { Link });
	const TArray<FSimpleLinkNavModifier>& Processed = Modifier.GetSimpleLinks();
	if (Processed.Num() != 1 || Processed[0].Links.Num() != 1)
	{
		Test.AddError(FString::Printf(TEXT("The link processor emitted %d simple link modifiers with %d point links for one point link")
			, Processed.Num(), Processed.Num() > 0 ? Processed[0].Links.Num() : 0));
		return Authored;
	}
	const FNavigationLink& BakedLink = Processed[0].Links[0];
	const FTransform& LocalToWorld = Processed[0].LocalToWorld;
	return { LocalToWorld.TransformPosition(BakedLink.Left), LocalToWorld.TransformPosition(BakedLink.Right), BakedLink.Direction };
}

// ENavMeshLinkDirection mirrors ENavLinkDirection value for value.
ENavMeshLinkDirection ToRecordDirection(const ENavLinkDirection::Type Direction)
{
	return static_cast<ENavMeshLinkDirection>(Direction);
}

// The world-space X of the navmesh tile border nearest NearX; Recast's x axis is world X negated.
double FindTileBorderX(const ARecastNavMesh& NavMesh, const double NearX)
{
	const dtNavMeshParams* Params = NavMesh.GetRecastMesh()->getParams();
	const double TileSize = NavMesh.GetTileSizeUU();
	const double BorderIndex = FMath::RoundToDouble((-NearX - Params->orig[0]) / TileSize);
	return -(Params->orig[0] + BorderIndex * TileSize);
}

// Detour connects a link's far end only to a polygon other than its base end's, and only in a neighbouring tile, so each test link
// has its ends projected onto the floor on the two sides of a tile border.
bool MakeLinkAcrossTileBorder(FAutomationTestBase& Test, const ARecastNavMesh& NavMesh, const double Y, const ENavLinkDirection::Type Direction
	, FAuthoredLink& OutLink)
{
	const double BorderX = FindTileBorderX(NavMesh, 0.0);
	const FVector ProjectExtent(10.0, 10.0, 250.0);
	FNavLocation LeftLocation;
	FNavLocation RightLocation;
	if (!NavMesh.ProjectPoint(FVector(BorderX - EndOffsetFromBorder, Y, 50.0), LeftLocation, ProjectExtent)
		|| !NavMesh.ProjectPoint(FVector(BorderX + EndOffsetFromBorder, Y, 50.0), RightLocation, ProjectExtent))
	{
		Test.AddError(FString::Printf(TEXT("The floor is not on the navmesh around (%.0f, %.0f)"), BorderX, Y));
		return false;
	}

	int32 LeftTileX = 0;
	int32 LeftTileY = 0;
	int32 RightTileX = 0;
	int32 RightTileY = 0;
	const bool bTilesFound = NavMesh.GetNavMeshTileXY(LeftLocation.Location, LeftTileX, LeftTileY)
		&& NavMesh.GetNavMeshTileXY(RightLocation.Location, RightTileX, RightTileY);
	Test.TestTrue(TEXT("The link's ends lie in adjacent tiles"), bTilesFound && FMath::Abs(LeftTileX - RightTileX) == 1 && LeftTileY == RightTileY);
	Test.TestTrue(TEXT("The link's ends lie on different polygons"), LeftLocation.NodeRef != RightLocation.NodeRef);

	OutLink.Left = LeftLocation.Location;
	OutLink.Right = RightLocation.Location;
	OutLink.Direction = Direction;
	return true;
}

// Spawns a nav link proxy holding exactly Links, at the origin so its local points are world points, and rebuilds the navmesh.
ANavLinkProxy* PlaceLinks(FAutomationTestBase& Test, FNavMeshTestEnvironment& Environment, TConstArrayView<FAuthoredLink> Links)
{
	ANavLinkProxy* Proxy = Environment.World->SpawnActor<ANavLinkProxy>();
	if (Proxy == nullptr)
	{
		Test.AddError(TEXT("Failed to spawn ANavLinkProxy"));
		return nullptr;
	}
	Test.TestTrue(TEXT("The proxy sits at the origin"), Proxy->GetActorTransform().Equals(FTransform::Identity));

	// the constructor adds a default link
	Proxy->PointLinks.Reset();
	for (const FAuthoredLink& Authored : Links)
	{
		FNavigationLink& Link = Proxy->PointLinks.Emplace_GetRef(Authored.Left, Authored.Right);
		Link.Direction = Authored.Direction;
		Link.SetAreaClass(UNavArea_Default::StaticClass());
	}
	// a C++ write to PointLinks notifies no one; in the editor PostEditChangeProperty makes this call
	FNavigationSystem::UpdateActorData(*Proxy);
	GFrameCounter++;
	Environment.NavSys->Tick(TickDeltaSeconds);
	Environment.NavSys->Build();
	return Proxy;
}

// The three links the listing and radius tests use: one per direction, one per row.
ANavLinkProxy* PlaceThreeLinks(FAutomationTestBase& Test, FNavMeshTestEnvironment& Environment, TArray<FAuthoredLink>& OutAuthored)
{
	const ENavLinkDirection::Type Directions[NumLinkRows] = { ENavLinkDirection::BothWays, ENavLinkDirection::LeftToRight
		, ENavLinkDirection::RightToLeft };
	OutAuthored.Reset();
	for (int32 Index = 0; Index < NumLinkRows; ++Index)
	{
		if (!MakeLinkAcrossTileBorder(Test, *Environment.NavMesh, LinkRowsY[Index], Directions[Index], OutAuthored.AddDefaulted_GetRef()))
		{
			return nullptr;
		}
	}
	return PlaceLinks(Test, Environment, OutAuthored);
}

const FNavMeshLinkInfo* FindByLeft(const TArray<FNavMeshLinkInfo>& Links, const FVector& Left)
{
	return Links.FindByPredicate([&Left](const FNavMeshLinkInfo& Link) { return Link.Left.Equals(Left, PositionTolerance); });
}

bool IsSameRecord(const FNavMeshLinkInfo& A, const FNavMeshLinkInfo& B)
{
	return A.Start == B.Start && A.End == B.End && A.Left == B.Left && A.Right == B.Right && A.Direction == B.Direction
		&& A.AreaClass == B.AreaClass && A.bGenerated == B.bGenerated && A.bDisabledByGenerator == B.bDisabledByGenerator
		&& A.bBothEndsConnected == B.bBothEndsConnected;
}

// Puts navigation data that is not a Recast navmesh in the navigation system's data set for the default agent, in place of the navmesh.
AAbstractNavData* ReplaceNavMeshWithNonRecastData(FNavMeshTestEnvironment& Environment)
{
	Environment.NavSys->UnregisterNavData(Environment.NavMesh);
	AAbstractNavData* NonRecastData = Environment.World->SpawnActor<AAbstractNavData>();
	if (NonRecastData != nullptr)
	{
		NonRecastData->SetConfig(Environment.NavSys->GetDefaultSupportedAgentConfig());
		Environment.NavSys->NavDataSet.Add(NonRecastData);
	}
	return NonRecastData;
}

// The raises GetNavMeshLinks and GetNavMeshLinksInRadius share. Call runs one of them on World for AgentName; What names it in messages.
// False when the environment failed to set up or the non-Recast data could not be spawned; true when it ran or the environment was skipped.
bool TestSharedRaises(FAutomationTestBase& Test, const TFunction<void(UWorld*, FName)>& Call, const TCHAR* What)
{
	FString Error = CaptureScriptError([&Call]() { Call(nullptr, NAME_None); });
	Test.TestTrue(FString::Printf(TEXT("%s: a null world raises"), What), Error.Contains(TEXT("World must not be null")));

	{
		const FScopedBlankWorld Blank(TEXT("NavigationEditorSubsystemLinksBlankWorld"));
		UWorld* BlankWorld = Blank.World;
		Error = CaptureScriptError([&Call, BlankWorld]() { Call(BlankWorld, NAME_None); });
		Test.TestTrue(FString::Printf(TEXT("%s: no navigation system raises"), What), Error.Contains(TEXT("has no navigation system")));
	}

	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(Test))
	{
		return Environment.bSkipped;
	}
	UWorld* World = Environment.World;

	Error = CaptureScriptError([&Call, World]() { Call(World, TEXT("NoSuchAgent")); });
	Test.TestTrue(FString::Printf(TEXT("%s: an unknown agent raises and lists the supported agents"), What)
		, Error.Contains(TEXT("'NoSuchAgent' is not supported")) && Error.Contains(TEXT("Default")));

	AAbstractNavData* NonRecastData = ReplaceNavMeshWithNonRecastData(Environment);
	if (NonRecastData == nullptr)
	{
		Test.AddError(TEXT("Failed to spawn AAbstractNavData"));
		return false;
	}
	Error = CaptureScriptError([&Call, World]() { Call(World, NAME_None); });
	Test.TestTrue(FString::Printf(TEXT("%s: navigation data that is not a navmesh raises"), What)
		, Error.Contains(TEXT("Only navmesh navigation data holds nav links")) && Error.Contains(NonRecastData->GetName()));
	Error = CaptureScriptError([&Call, World]() { Call(World, TEXT("Default")); });
	Test.TestTrue(FString::Printf(TEXT("%s: navigation data of a named agent that is not a navmesh raises"), What)
		, Error.Contains(TEXT("Only navmesh navigation data holds nav links")));
	Environment.NavSys->NavDataSet.Remove(NonRecastData);
	NonRecastData->Destroy();

	// the navmesh stays unregistered: the system keeps its default data pointer, which the default agent lookup skips
	Error = CaptureScriptError([&Call, World]() { Call(World, TEXT("Default")); });
	Test.TestTrue(FString::Printf(TEXT("%s: a supported agent without navigation data raises"), What)
		, Error.Contains(TEXT("No navigation data is registered for agent 'Default'")));
	Error = CaptureScriptError([&Call, World]() { Call(World, NAME_None); });
	Test.TestTrue(FString::Printf(TEXT("%s: the default agent without registered data raises"), What)
		, Error.Contains(TEXT("No navigation data is registered for agent '(default)'")));
	return true;
}

} // namespace UE::NavigationEditor::LinksTest

namespace LinksTest = UE::NavigationEditor::LinksTest;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEditorSubsystem_AuthoredLinksAreListed,
	"System.Navigation.Scripting.Links.AuthoredLinksAreListed",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationEditorSubsystem_AuthoredLinksAreListed::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return Environment.bSkipped;
	}
	UWorld* World = Environment.World;

	TArray<LinksTest::FAuthoredLink> Authored;
	const ANavLinkProxy* Proxy = LinksTest::PlaceThreeLinks(*this, Environment, Authored);
	if (Proxy == nullptr)
	{
		return false;
	}

	TArray<FNavMeshLinkInfo> Links;
	const FString Error = CaptureScriptError([World, &Links]() { Links = UNavigationEditorSubsystem::GetNavMeshLinks(World); });
	TestTrue(TEXT("Listing the links raises nothing"), Error.IsEmpty());
	TestEqual(TEXT("One record per authored link"), Links.Num(), Authored.Num());

	const float SnapRadius = FNavigationLink().SnapRadius;
	TArray<FString> BakedDirectionValues;
	for (const LinksTest::FAuthoredLink& AuthoredLink : Authored)
	{
		const LinksTest::FAuthoredLink Link = LinksTest::ToBaked(*this, *Proxy, AuthoredLink);
		BakedDirectionValues.Add(LexToString(static_cast<int32>(LinksTest::ToRecordDirection(Link.Direction))));
		// matching by Left also pins the pairing of drawn and authored data: a mispairing swaps directions between records
		const FNavMeshLinkInfo* Record = LinksTest::FindByLeft(Links, Link.Left);
		if (!TestNotNull(*FString::Printf(TEXT("A record has the baked Left %s"), *Link.Left.ToString()), Record))
		{
			continue;
		}
		TestTrue(TEXT("Right is the baked Right"), Record->Right.Equals(Link.Right, LinksTest::PositionTolerance));
		TestTrue(TEXT("Direction is the baked direction"), Record->Direction == LinksTest::ToRecordDirection(Link.Direction));
		TestTrue(TEXT("AreaClass is the link's area"), Record->AreaClass.Get() == UNavArea_Default::StaticClass());
		TestFalse(TEXT("An authored link is not generated"), Record->bGenerated);
		TestFalse(TEXT("An authored link is not disabled by the generator"), Record->bDisabledByGenerator);
		TestTrue(TEXT("Both ends are connected"), Record->bBothEndsConnected);

		// the drawn arc starts at the snapped Left, or at the snapped Right for a RightToLeft link
		const FVector& ExpectedStart = Link.Direction == ENavLinkDirection::RightToLeft ? Link.Right : Link.Left;
		TestTrue(FString::Printf(TEXT("Start %s is within the snap radius of %s"), *Record->Start.ToString(), *ExpectedStart.ToString())
			, FVector::DistSquared2D(Record->Start, ExpectedStart) <= FMath::Square(SnapRadius));
	}

	RunPython(*this, FString::Printf(TEXT(
		"world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()\n"
		"links = unreal.NavigationEditorSubsystem.get_nav_mesh_links(world)\n"
		"assert len(links) == 3, len(links)\n"
		"directions = []\n"
		"for link in links:\n"
		"    assert isinstance(link, unreal.NavMeshLinkInfo)\n"
		"    for name in ('start', 'end', 'left', 'right'):\n"
		"        assert isinstance(getattr(link, name), unreal.Vector), name\n"
		"    assert isinstance(link.direction, unreal.NavMeshLinkDirection)\n"
		"    directions.append(link.direction)\n"
		"    assert link.area_class is not None\n"
		"    assert link.generated is False\n"
		"    assert link.disabled_by_generator is False\n"
		"    assert link.both_ends_connected is True\n"
		"assert sorted(direction.value for direction in directions) == sorted([%s]), directions\n"
		"try:\n"
		"    links[0].start = unreal.Vector(0.0, 0.0, 0.0)\n"
		"except Exception:\n"
		"    pass\n"
		"else:\n"
		"    raise AssertionError('a record field is read-only')\n"), *FString::Join(BakedDirectionValues, TEXT(", "))));

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEditorSubsystem_UnconnectedEndIsReported,
	"System.Navigation.Scripting.Links.UnconnectedEndIsReported",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationEditorSubsystem_UnconnectedEndIsReported::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return Environment.bSkipped;
	}
	UWorld* World = Environment.World;

	// the Right ends float 150 above the floor, out of the snap height (the navmesh's step height) and inside the bounds volume
	constexpr double RaisedRightHeight = 150.0;
	TArray<LinksTest::FAuthoredLink> Authored;
	Authored.SetNum(2);
	if (!LinksTest::MakeLinkAcrossTileBorder(*this, *Environment.NavMesh, LinksTest::LinkRowsY[0], ENavLinkDirection::LeftToRight, Authored[0])
		|| !LinksTest::MakeLinkAcrossTileBorder(*this, *Environment.NavMesh, LinksTest::LinkRowsY[1], ENavLinkDirection::RightToLeft, Authored[1]))
	{
		return false;
	}
	for (LinksTest::FAuthoredLink& Link : Authored)
	{
		Link.Right.Z += RaisedRightHeight;
	}
	const ANavLinkProxy* Proxy = LinksTest::PlaceLinks(*this, Environment, Authored);
	if (Proxy == nullptr)
	{
		return false;
	}

	TArray<FNavMeshLinkInfo> Links;
	const FString Error = CaptureScriptError([World, &Links]() { Links = UNavigationEditorSubsystem::GetNavMeshLinks(World); });
	TestTrue(TEXT("Listing the links raises nothing"), Error.IsEmpty());
	TestEqual(TEXT("One record per authored link"), Links.Num(), Authored.Num());
	for (const LinksTest::FAuthoredLink& AuthoredLink : Authored)
	{
		const LinksTest::FAuthoredLink Link = LinksTest::ToBaked(*this, *Proxy, AuthoredLink);
		const FNavMeshLinkInfo* Record = LinksTest::FindByLeft(Links, Link.Left);
		if (!TestNotNull(*FString::Printf(TEXT("A record has the baked Left %s"), *Link.Left.ToString()), Record))
		{
			continue;
		}
		TestFalse(TEXT("A link with a raised end does not have both ends connected"), Record->bBothEndsConnected);
		TestTrue(TEXT("Right is the baked Right"), Record->Right.Equals(Link.Right, LinksTest::PositionTolerance));
		TestTrue(TEXT("Direction is the baked direction"), Record->Direction == LinksTest::ToRecordDirection(Link.Direction));
	}
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEditorSubsystem_GeneratedLinksAreListed,
	"System.Navigation.Scripting.Links.GeneratedLinksAreListed",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationEditorSubsystem_GeneratedLinksAreListed::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return Environment.bSkipped;
	}
	UWorld* World = Environment.World;

	// a walkable ledge 100 above the floor top, in a corner clear of the environment's obstacles and inside the bounds volume
	constexpr double LedgeHeight = 100.0;
	AActor* LedgeActor = World->SpawnActor<AActor>();
	if (LedgeActor == nullptr)
	{
		AddError(TEXT("Failed to spawn the ledge actor"));
		return false;
	}
	UBoxComponent* Ledge = NewObject<UBoxComponent>(LedgeActor, TEXT("LedgeBox"));
	Ledge->SetBoxExtent(FVector(200.0, 200.0, LedgeHeight * 0.5));
	Ledge->SetWorldLocation(FVector(-1400.0, -1400.0, Environment.FloorHalfExtent.Z + LedgeHeight * 0.5));
	Ledge->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
	Ledge->SetMobility(EComponentMobility::Static);
	LedgeActor->SetRootComponent(Ledge);
	Ledge->RegisterComponent();
	GFrameCounter++;
	Environment.NavSys->Tick(TickDeltaSeconds);

	// the rebuild reconstructs the generator, which reads the toggle
	Environment.NavMesh->bGenerateNavLinks = true;
	Environment.NavSys->Build();

	TArray<FNavMeshLinkInfo> Links;
	FString Error = CaptureScriptError([World, &Links]() { Links = UNavigationEditorSubsystem::GetNavMeshLinks(World); });
	TestTrue(TEXT("Listing the links raises nothing"), Error.IsEmpty());
	int32 NumGenerated = 0;
	for (const FNavMeshLinkInfo& Link : Links)
	{
		if (Link.bGenerated)
		{
			++NumGenerated;
			TestFalse(TEXT("No modifier disables a generated link"), Link.bDisabledByGenerator);
			TestFalse(TEXT("A generated link's Left differs from its Right"), Link.Left.Equals(Link.Right));
		}
	}
	TestTrue(TEXT("The ledge yields at least one generated link"), NumGenerated > 0);

	Environment.NavMesh->bGenerateNavLinks = false;
	Environment.NavSys->Build();
	Error = CaptureScriptError([World, &Links]() { Links = UNavigationEditorSubsystem::GetNavMeshLinks(World); });
	TestTrue(TEXT("Listing the links again raises nothing"), Error.IsEmpty());
	TestFalse(TEXT("Without link generation no record is generated")
		, Links.ContainsByPredicate([](const FNavMeshLinkInfo& Link) { return Link.bGenerated; }));
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEditorSubsystem_LinksInRadius,
	"System.Navigation.Scripting.Links.LinksInRadius",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationEditorSubsystem_LinksInRadius::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return Environment.bSkipped;
	}
	UWorld* World = Environment.World;

	// a built navmesh with no links
	{
		TArray<FNavMeshLinkInfo> AllLinks;
		TArray<FNavMeshLinkInfo> NearLinks;
		const FVector Origin = Environment.NavMeshOrigin;
		const FString Error = CaptureScriptError([World, &Origin, &AllLinks, &NearLinks]()
		{
			AllLinks = UNavigationEditorSubsystem::GetNavMeshLinks(World);
			NearLinks = UNavigationEditorSubsystem::GetNavMeshLinksInRadius(World, Origin, 1000.0);
		});
		TestTrue(TEXT("Reading a navmesh without links raises nothing"), Error.IsEmpty());
		TestTrue(TEXT("A navmesh without links lists none"), AllLinks.IsEmpty() && NearLinks.IsEmpty());
	}

	TArray<LinksTest::FAuthoredLink> Authored;
	if (!LinksTest::PlaceThreeLinks(*this, Environment, Authored))
	{
		return false;
	}
	const LinksTest::FAuthoredLink& LinkA = Authored[0];

	// the rows are at least 1200 apart, so a disc of 200 around a point of link A reaches no point of the other two; A's ends lie 150 from the
	// tile border between them, so the square around A's Right reaches into the tile of A's Left, where A is stored
	constexpr double Radius = 200.0;
	TArray<FNavMeshLinkInfo> AllLinks;
	TArray<FNavMeshLinkInfo> AroundLeft;
	TArray<FNavMeshLinkInfo> AroundRight;
	TArray<FNavMeshLinkInfo> AboveLeft;
	TArray<FNavMeshLinkInfo> WholeFloor;
	TArray<FNavMeshLinkInfo> AwayFromLinks;
	TArray<FNavMeshLinkInfo> OutsideBounds;
	TArray<FNavMeshLinkInfo> BeyondGrid;
	const FString Error = CaptureScriptError([&]()
	{
		AllLinks = UNavigationEditorSubsystem::GetNavMeshLinks(World);
		AroundLeft = UNavigationEditorSubsystem::GetNavMeshLinksInRadius(World, LinkA.Left, Radius);
		AroundRight = UNavigationEditorSubsystem::GetNavMeshLinksInRadius(World, LinkA.Right, Radius);
		AboveLeft = UNavigationEditorSubsystem::GetNavMeshLinksInRadius(World, LinkA.Left + FVector(0.0, 0.0, 500.0), Radius);
		WholeFloor = UNavigationEditorSubsystem::GetNavMeshLinksInRadius(World, FVector::ZeroVector, 4.0 * Environment.FloorHalfExtent.X);
		AwayFromLinks = UNavigationEditorSubsystem::GetNavMeshLinksInRadius(World, FVector(-1500.0, -800.0, 10.0), Radius);
		OutsideBounds = UNavigationEditorSubsystem::GetNavMeshLinksInRadius(World, FVector(100000.0, 100000.0, 0.0), Radius);
		// finite, but past the int32 tile grid
		BeyondGrid = UNavigationEditorSubsystem::GetNavMeshLinksInRadius(World, FVector(1.0e15, 0.0, 0.0), 100.0);
	});
	TestTrue(TEXT("Valid radius reads raise nothing"), Error.IsEmpty());

	const FNavMeshLinkInfo* RecordA = LinksTest::FindByLeft(AllLinks, LinkA.Left);
	if (!TestNotNull(TEXT("GetNavMeshLinks lists link A"), RecordA))
	{
		return false;
	}
	TestTrue(TEXT("Around A's Left: exactly A's record"), AroundLeft.Num() == 1 && LinksTest::IsSameRecord(AroundLeft[0], *RecordA));
	TestTrue(TEXT("Around A's Right: exactly A's record"), AroundRight.Num() == 1 && LinksTest::IsSameRecord(AroundRight[0], *RecordA));
	TestTrue(TEXT("Height is ignored: 500 above A's Left still finds A"), AboveLeft.Num() == 1 && LinksTest::IsSameRecord(AboveLeft[0], *RecordA));
	TestEqual(TEXT("A disc covering the floor lists every link"), WholeFloor.Num(), AllLinks.Num());
	for (const FNavMeshLinkInfo& Link : AllLinks)
	{
		TestTrue(TEXT("A disc covering the floor lists the same records")
			, WholeFloor.ContainsByPredicate([&Link](const FNavMeshLinkInfo& Other) { return LinksTest::IsSameRecord(Other, Link); }));
	}
	TestTrue(TEXT("A disc on the floor away from every link lists none"), AwayFromLinks.IsEmpty());
	TestTrue(TEXT("A disc outside the navmesh lists none"), OutsideBounds.IsEmpty());
	TestTrue(TEXT("A disc past the tile grid lists none"), BeyondGrid.IsEmpty());

	RunPython(*this, FString::Printf(TEXT(
		"world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()\n"
		"links = unreal.NavigationEditorSubsystem.get_nav_mesh_links_in_radius(world, unreal.Vector(%f, %f, %f), %f)\n"
		"assert len(links) == 1, len(links)\n"
		"assert isinstance(links[0], unreal.NavMeshLinkInfo)\n"), LinkA.Left.X, LinkA.Left.Y, LinkA.Left.Z, Radius));

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEditorSubsystem_LinksRaises,
	"System.Navigation.Scripting.Links.Raises",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationEditorSubsystem_LinksRaises::RunTest(const FString& Parameters)
{
	LinksTest::TestSharedRaises(*this, [](UWorld* World, const FName AgentName)
	{
		UNavigationEditorSubsystem::GetNavMeshLinks(World, AgentName);
	}, TEXT("GetNavMeshLinks"));
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEditorSubsystem_LinksInRadiusRaises,
	"System.Navigation.Scripting.Links.RadiusRaises",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationEditorSubsystem_LinksInRadiusRaises::RunTest(const FString& Parameters)
{
	if (!LinksTest::TestSharedRaises(*this, [](UWorld* World, const FName AgentName)
		{
			UNavigationEditorSubsystem::GetNavMeshLinksInRadius(World, FVector::ZeroVector, 100.0, AgentName);
		}, TEXT("GetNavMeshLinksInRadius")))
	{
		return !HasAnyErrors();
	}

	const FVector NaNLocation(std::numeric_limits<double>::quiet_NaN(), 0.0, 0.0);
	FString Error = CaptureScriptError([&NaNLocation]()
	{
		UNavigationEditorSubsystem::GetNavMeshLinksInRadius(nullptr, NaNLocation, 100.0);
	});
	TestTrue(TEXT("A non-finite location raises before a null world"), Error.Contains(TEXT("Location must be finite")));

	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return Environment.bSkipped;
	}
	UWorld* World = Environment.World;
	const FVector Origin = Environment.NavMeshOrigin;

	Error = CaptureScriptError([World, &NaNLocation]() { UNavigationEditorSubsystem::GetNavMeshLinksInRadius(World, NaNLocation, 100.0); });
	TestTrue(TEXT("A non-finite location raises"), Error.Contains(TEXT("Location must be finite")));

	const double InvalidRadii[] = { 0.0, -1.0, std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity() };
	for (const double Radius : InvalidRadii)
	{
		Error = CaptureScriptError([World, &Origin, Radius]() { UNavigationEditorSubsystem::GetNavMeshLinksInRadius(World, Origin, Radius); });
		TestTrue(FString::Printf(TEXT("Radius %g raises"), Radius), Error.Contains(TEXT("Radius must be positive and finite")));
	}

	// finite inputs whose box overflows to infinity pass the entry checks and stop at the extents check
	Error = CaptureScriptError([World]()
	{
		constexpr double Huge = std::numeric_limits<double>::max();
		UNavigationEditorSubsystem::GetNavMeshLinksInRadius(World, FVector(Huge, 0.0, 0.0), Huge);
	});
	TestTrue(TEXT("A box that overflows raises"), Error.Contains(TEXT("Query extents must be finite")));

	Error = CaptureScriptError([World, &Origin]() { UNavigationEditorSubsystem::GetNavMeshLinksInRadius(World, Origin, 1.0e12); });
	TestTrue(TEXT("A disc covering more tiles than the navmesh allows raises")
		, Error.Contains(TEXT("Query covers")) && Error.Contains(TEXT("a nav link query visits at most")));

	{
		const float TileSize = Environment.NavMesh->TileSizeUU;
		Environment.NavMesh->TileSizeUU = 0.0f;
		Error = CaptureScriptError([World, &Origin]() { UNavigationEditorSubsystem::GetNavMeshLinksInRadius(World, Origin, 100.0); });
		Environment.NavMesh->TileSizeUU = TileSize;
		TestTrue(TEXT("A navmesh without a tile size raises"), Error.Contains(TEXT("has no valid tile size")));
	}

	return !HasAnyErrors();
}

#endif // WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR
