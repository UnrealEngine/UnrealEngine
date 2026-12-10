// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR

#include "Engine/World.h"
#include "NavCorridorScriptingTestUtils.h"
#include "NavCorridorTestEnvironment.h"
#include "NavCorridorTestingComponent.h"
#include "Scripting/NavCorridorTestingLibrary.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

namespace UE::NavCorridor::TestUtils
{

// the floor of FNavMeshTestEnvironment spans +-2000 at Z 0..10; these corners and edges keep clear of its obstacles
const FVector CornerSouthWest(-1700.0, -1700.0, 60.0);
const FVector CornerNorthEast(1700.0, 1700.0, 60.0);
const FVector CornerNorthWest(-1700.0, 1700.0, 60.0);
const FVector EdgeNorth(0.0, 1500.0, 60.0);
// 10 km beyond the floor's east edge
const FVector OffNavMesh(1000000.0, 0.0, 60.0);

UNavCorridorTestingComponent* SpawnTestingComponent(FAutomationTestBase& Test, UWorld& World, const FVector& Location)
{
	const ANavCorridorTestingActor* Actor = World.SpawnActor<ANavCorridorTestingActor>(Location, FRotator::ZeroRotator);
	UNavCorridorTestingComponent* Component = Actor ? Actor->FindComponentByClass<UNavCorridorTestingComponent>() : nullptr;
	Test.TestNotNull(TEXT("Testing actor and its component spawned"), Component);
	return Component;
}

// the component's inputs are protected; set them through reflection as a script's set_editor_property does
bool SetGoalActor(FAutomationTestBase& Test, UNavCorridorTestingComponent& Component, AActor* GoalActor)
{
	const FObjectProperty* Property = CastField<FObjectProperty>(UNavCorridorTestingComponent::StaticClass()->FindPropertyByName(TEXT("GoalActor")));
	if (!Test.TestNotNull(TEXT("GoalActor property exists"), Property))
	{
		return false;
	}
	Property->SetObjectPropertyValue_InContainer(&Component, GoalActor);
	return true;
}

bool SetBoolInput(FAutomationTestBase& Test, UNavCorridorTestingComponent& Component, const TCHAR* Name, const bool bValue)
{
	const FBoolProperty* Property = CastField<FBoolProperty>(UNavCorridorTestingComponent::StaticClass()->FindPropertyByName(Name));
	if (!Test.TestNotNull(FString::Printf(TEXT("%s property exists"), Name), Property))
	{
		return false;
	}
	Property->SetPropertyValue_InContainer(&Component, bValue);
	return true;
}

FNavCorridorTestingResult ReadResult(FAutomationTestBase& Test, const UNavCorridorTestingComponent* Component)
{
	FNavCorridorTestingResult Result;
	const FString Error = CaptureScriptError([&Result, Component]()
	{
		Result = UNavCorridorTestingLibrary::GetCorridorTestingResult(Component);
	});
	Test.TestTrue(FString::Printf(TEXT("No script error (%s)"), *Error), Error.IsEmpty());
	return Result;
}

} // namespace UE::NavCorridor::TestUtils

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavCorridorTestingLibrary_CorridorToGoal,
	"System.Navigation.NavCorridor.Scripting.CorridorToGoal",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavCorridorTestingLibrary_CorridorToGoal::RunTest(const FString& Parameters)
{
	using namespace UE::NavCorridor::TestUtils;

	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return Environment.bSkipped;
	}

	UNavCorridorTestingComponent* Component = SpawnTestingComponent(*this, *Environment.World, CornerSouthWest);
	UNavCorridorTestingComponent* GoalComponent = SpawnTestingComponent(*this, *Environment.World, CornerNorthEast);
	if (!Component || !GoalComponent || !SetGoalActor(*this, *Component, GoalComponent->GetOwner()))
	{
		return false;
	}
	Component->UpdateTests();

	const FNavCorridorTestingResult Result = ReadResult(*this, Component);
	TestTrue(TEXT("The corridor has portals"), Result.Portals.Num() > 1);
	TestEqual(TEXT("Every portal of the corridor is returned"), Result.Portals.Num(), Component->GetCorridor().Portals.Num());
	TestTrue(TEXT("The path has a start and an end"), Result.PathPoints.Num() >= 2);
	TestFalse(TEXT("The path is complete"), Result.bPathIsPartial);
	if (Result.Portals.Num() > 0)
	{
		TestTrue(TEXT("The first portal is at the start"), FVector::Dist2D(Result.Portals[0].Location, CornerSouthWest) < 200.0);
	}
	if (Result.PathPoints.Num() > 0)
	{
		TestTrue(TEXT("The path ends at the goal"), FVector::Dist2D(Result.PathPoints.Last(), CornerNorthEast) < 100.0);
	}
	TestEqual(TEXT("No nearest location without follow"), Result.NearestPathLocation, FNavigationSystem::InvalidLocation);
	TestEqual(TEXT("No look-ahead without follow"), Result.LookAheadLocation, FNavigationSystem::InvalidLocation);
	TestEqual(TEXT("No clamped look-ahead without follow"), Result.ClampedLookAheadLocation, FNavigationSystem::InvalidLocation);

	RunPython(*this, FString::Printf(TEXT(
		"comp = unreal.find_object(None, r'%s')\n"
		"assert comp is not None\n"
		"result = unreal.NavCorridorTestingLibrary.get_corridor_testing_result(comp)\n"
		"assert isinstance(result, unreal.NavCorridorTestingResult), type(result)\n"
		"assert len(result.portals) == %d, len(result.portals)\n"
		"portal = result.portals[0]\n"
		"assert isinstance(portal, unreal.NavCorridorTestingPortal), type(portal)\n"
		"for name in ('left', 'right', 'location'):\n"
		"    assert isinstance(getattr(portal, name), unreal.Vector), name\n"
		"    assert isinstance(portal.get_editor_property(name), unreal.Vector), name\n"
		"assert isinstance(portal.is_path_corner, bool)\n"
		"assert len(result.path_points) == %d, len(result.path_points)\n"
		"assert result.path_is_partial is False\n"),
		*Component->GetPathName(), Result.Portals.Num(), Result.PathPoints.Num()));

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavCorridorTestingLibrary_GoalOffNavMesh,
	"System.Navigation.NavCorridor.Scripting.GoalOffNavMeshReturnsNoCorridor",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavCorridorTestingLibrary_GoalOffNavMesh::RunTest(const FString& Parameters)
{
	using namespace UE::NavCorridor::TestUtils;

	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return Environment.bSkipped;
	}
	TestFalse(TEXT("The goal location is off the navmesh"), Environment.IsPointOnNavMesh(OffNavMesh));

	UNavCorridorTestingComponent* Component = SpawnTestingComponent(*this, *Environment.World, CornerSouthWest);
	AActor* GoalActor = Environment.World->SpawnActor<ANavCorridorTestingActor>(OffNavMesh, FRotator::ZeroRotator);
	if (!Component || !TestNotNull(TEXT("Goal actor spawned"), GoalActor) || !SetGoalActor(*this, *Component, GoalActor))
	{
		return false;
	}
	Component->UpdateTests();

	const FNavCorridorTestingResult Result = ReadResult(*this, Component);
	TestEqual(TEXT("No portals"), Result.Portals.Num(), 0);
	TestEqual(TEXT("No path points"), Result.PathPoints.Num(), 0);
	TestFalse(TEXT("No partial path"), Result.bPathIsPartial);
	TestEqual(TEXT("No nearest location"), Result.NearestPathLocation, FNavigationSystem::InvalidLocation);
	TestEqual(TEXT("No look-ahead"), Result.LookAheadLocation, FNavigationSystem::InvalidLocation);
	TestEqual(TEXT("No clamped look-ahead"), Result.ClampedLookAheadLocation, FNavigationSystem::InvalidLocation);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavCorridorTestingLibrary_FollowGoalCorridor,
	"System.Navigation.NavCorridor.Scripting.FollowGoalCorridor",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavCorridorTestingLibrary_FollowGoalCorridor::RunTest(const FString& Parameters)
{
	using namespace UE::NavCorridor::TestUtils;

	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return Environment.bSkipped;
	}

	// the follower reads the goal component's corridor, so that one is computed first
	UNavCorridorTestingComponent* GoalComponent = SpawnTestingComponent(*this, *Environment.World, CornerNorthEast);
	UNavCorridorTestingComponent* GoalOfGoal = SpawnTestingComponent(*this, *Environment.World, CornerNorthWest);
	UNavCorridorTestingComponent* Follower = SpawnTestingComponent(*this, *Environment.World, EdgeNorth);
	if (!GoalComponent || !GoalOfGoal || !Follower || !SetGoalActor(*this, *GoalComponent, GoalOfGoal->GetOwner()))
	{
		return false;
	}
	GoalComponent->UpdateTests();
	if (!TestTrue(TEXT("The goal component has a corridor"), GoalComponent->GetCorridor().IsValid()))
	{
		return false;
	}

	if (!SetGoalActor(*this, *Follower, GoalComponent->GetOwner()) || !SetBoolInput(*this, *Follower, TEXT("bFollowPathOnGoalCorridor"), true))
	{
		return false;
	}
	Follower->UpdateTests();

	const FNavCorridorTestingResult Result = ReadResult(*this, Follower);
	TestNotEqual(TEXT("Nearest location computed"), Result.NearestPathLocation, FNavigationSystem::InvalidLocation);
	TestNotEqual(TEXT("Look-ahead computed"), Result.LookAheadLocation, FNavigationSystem::InvalidLocation);
	TestNotEqual(TEXT("Clamped look-ahead computed"), Result.ClampedLookAheadLocation, FNavigationSystem::InvalidLocation);
	TestTrue(TEXT("The nearest location lies near the goal's corridor"), FVector::Dist2D(Result.NearestPathLocation, EdgeNorth) < 400.0);

	if (!SetBoolInput(*this, *Follower, TEXT("bFollowPathOnGoalCorridor"), false))
	{
		return false;
	}
	Follower->UpdateTests();

	TestFalse(TEXT("Turning follow off clears the nearest location"), Follower->GetNearestPathLocation().IsValid());
	TestFalse(TEXT("Turning follow off clears the look-ahead"), Follower->GetLookAheadPathLocation().IsValid());
	TestEqual(TEXT("Turning follow off clears the clamped look-ahead"), Follower->GetClampedLookAheadLocation(), FNavigationSystem::InvalidLocation);
	const FNavCorridorTestingResult ResultAfterOff = ReadResult(*this, Follower);
	TestEqual(TEXT("No nearest location after follow is turned off"), ResultAfterOff.NearestPathLocation, FNavigationSystem::InvalidLocation);
	TestEqual(TEXT("No look-ahead after follow is turned off"), ResultAfterOff.LookAheadLocation, FNavigationSystem::InvalidLocation);
	TestEqual(TEXT("No clamped look-ahead after follow is turned off"), ResultAfterOff.ClampedLookAheadLocation, FNavigationSystem::InvalidLocation);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavCorridorTestingLibrary_FollowWithoutGoalActor,
	"System.Navigation.NavCorridor.Scripting.FollowWithoutGoalActor",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavCorridorTestingLibrary_FollowWithoutGoalActor::RunTest(const FString& Parameters)
{
	using namespace UE::NavCorridor::TestUtils;

	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return Environment.bSkipped;
	}

	// with no goal actor the component follows its own corridor, and a path to its own location is a single point that builds none
	UNavCorridorTestingComponent* Component = SpawnTestingComponent(*this, *Environment.World, CornerSouthWest);
	if (!Component || !SetBoolInput(*this, *Component, TEXT("bFollowPathOnGoalCorridor"), true))
	{
		return false;
	}
	Component->UpdateTests();

	if (!TestTrue(TEXT("The path query ran"), Component->GetPath().IsValid()))
	{
		return false;
	}
	TestFalse(TEXT("A path to its own location builds no corridor"), Component->GetCorridor().IsValid());
	const FNavCorridorTestingResult Result = ReadResult(*this, Component);
	TestEqual(TEXT("No nearest location without a corridor to follow"), Result.NearestPathLocation, FNavigationSystem::InvalidLocation);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavCorridorTestingLibrary_Raises,
	"System.Navigation.NavCorridor.Scripting.InvalidComponentRaises",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavCorridorTestingLibrary_Raises::RunTest(const FString& Parameters)
{
	using namespace UE::NavCorridor::TestUtils;

	const FString Error = CaptureScriptError([]()
	{
		UNavCorridorTestingLibrary::GetCorridorTestingResult(nullptr);
	});
	TestFalse(TEXT("A null component raises"), Error.IsEmpty());

	UNavCorridorTestingComponent* GarbageComponent = NewObject<UNavCorridorTestingComponent>(GetTransientPackage());
	GarbageComponent->MarkAsGarbage();
	const FString GarbageError = CaptureScriptError([GarbageComponent]()
	{
		UNavCorridorTestingLibrary::GetCorridorTestingResult(GarbageComponent);
	});
	TestFalse(TEXT("A component marked as garbage raises"), GarbageError.IsEmpty());

	RunPython(*this, TEXT(
		"try:\n"
		"    unreal.NavCorridorTestingLibrary.get_corridor_testing_result(None)\n"
		"except RuntimeError:\n"
		"    pass\n"
		"else:\n"
		"    raise AssertionError('a None component raises')\n"));

	return !HasAnyErrors();
}

#endif // WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR
