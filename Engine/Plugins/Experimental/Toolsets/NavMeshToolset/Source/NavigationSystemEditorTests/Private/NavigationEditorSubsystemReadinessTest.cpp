// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR

#include <limits>

#include "Engine/World.h"
#include "NavigationEditorTestEnvironment.h"
#include "NavigationScriptingTestUtils.h"
#include "NavigationSystem.h"
#include "Scripting/NavigationEditorSubsystem.h"
#include "UObject/UnrealType.h"

using UE::Navigation::NavMeshTestUtils::FNavMeshTestEnvironment;
using UE::Navigation::ScriptingTestUtils::CaptureScriptError;
using UE::Navigation::ScriptingTestUtils::FScopedBlankWorld;
using UE::Navigation::ScriptingTestUtils::RunPython;

//----------------------------------------------------------------------//
// Readiness queries
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEditorSubsystem_ToolsAreStatic,
	"System.Navigation.Scripting.Build.EditorSubsystemToolsAreStatic",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationEditorSubsystem_ToolsAreStatic::RunTest(const FString& Parameters)
{
	// the editor subsystem dispatches tools without an instance, so every script-exposed function must be static
	constexpr int32 ExpectedNumExposed = 22;
	int32 NumExposed = 0;
	for (TFieldIterator<UFunction> It(UNavigationEditorSubsystem::StaticClass(), EFieldIteratorFlags::ExcludeSuper); It; ++It)
	{
		if (It->HasMetaData(TEXT("PythonCallable")) || It->HasMetaData(TEXT("AICallable")))
		{
			++NumExposed;
			TestTrue(FString::Printf(TEXT("%s is static"), *It->GetName()), It->HasAnyFunctionFlags(FUNC_Static));
		}
	}
	TestEqual(TEXT("Every PythonCallable or AICallable function of the subsystem is accounted for"), NumExposed, ExpectedNumExposed);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEditorSubsystem_Readiness,
	"System.Navigation.Scripting.Build.ReadinessQueries",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationEditorSubsystem_Readiness::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return Environment.bSkipped;
	}
	UWorld* World = Environment.World;

	const FVector Origin = Environment.NavMeshOrigin;
	const FVector FarAway(100000.0, 100000.0, 0.0);
	const double Radius = 300.0;
	bool bInside = false;
	bool bOutside = true;
	bool bSegmentInside = false;
	bool bSegmentOutside = true;
	const FString Error = CaptureScriptError([World, &Origin, &FarAway, Radius, &bInside, &bOutside, &bSegmentInside, &bSegmentOutside]()
	{
		bInside = UNavigationEditorSubsystem::IsNavigationDataReadyInRadius(World, Origin, Radius);
		bOutside = UNavigationEditorSubsystem::IsNavigationDataReadyInRadius(World, FarAway, Radius);
		bSegmentInside = UNavigationEditorSubsystem::IsNavigationDataReadyAlongSegment(World, Origin, Origin + FVector(500.0, 0.0, 0.0), Radius
			, TEXT("Default"));
		bSegmentOutside = UNavigationEditorSubsystem::IsNavigationDataReadyAlongSegment(World, FarAway, FarAway + FVector(500.0, 0.0, 0.0), Radius);
	});
	TestTrue(TEXT("Valid queries raise nothing"), Error.IsEmpty());
	TestTrue(TEXT("Built floor is ready"), bInside);
	TestFalse(TEXT("Far outside the bounds is not ready"), bOutside);
	TestTrue(TEXT("Segment over the built floor is ready"), bSegmentInside);
	TestFalse(TEXT("Segment far outside the bounds is not ready"), bSegmentOutside);

	// finite coordinates whose tile index leaves int32, where no tile can exist
	constexpr double BeyondGridCoordinate = 1.0e13;
	TestTrue(TEXT("The beyond-the-grid coordinate is more than MAX_int32 tiles from the origin")
		, BeyondGridCoordinate / Environment.NavMesh->GetTileSizeUU() > static_cast<double>(MAX_int32));
	bool bBeyondGrid = true;
	bool bBeyondGridY = true;
	bool bSegmentBeyondGrid = true;
	const FString BeyondGridError = CaptureScriptError([World, &bBeyondGrid, &bBeyondGridY, &bSegmentBeyondGrid]()
	{
		bBeyondGrid = UNavigationEditorSubsystem::IsNavigationDataReadyInRadius(World, FVector(BeyondGridCoordinate, 0.0, 0.0), 100.0);
		bBeyondGridY = UNavigationEditorSubsystem::IsNavigationDataReadyInRadius(World, FVector(0.0, -BeyondGridCoordinate, 0.0), 100.0);
		bSegmentBeyondGrid = UNavigationEditorSubsystem::IsNavigationDataReadyAlongSegment(World, FVector(-BeyondGridCoordinate, 0.0, 0.0)
			, FVector(-BeyondGridCoordinate, 100.0, 0.0), 100.0);
	});
	TestTrue(TEXT("Queries beyond the tile grid raise nothing"), BeyondGridError.IsEmpty());
	TestFalse(TEXT("A location beyond the tile grid is not ready"), bBeyondGrid);
	TestFalse(TEXT("A location beyond the tile grid along Y is not ready"), bBeyondGridY);
	TestFalse(TEXT("A segment beyond the tile grid is not ready"), bSegmentBeyondGrid);

	// the Python surface: the static calls take the world and answer for the editor world
	RunPython(*this, FString::Printf(TEXT(
		"world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()\n"
		"build = unreal.NavigationEditorSubsystem\n"
		"assert build.is_navigation_data_ready_in_radius(world, unreal.Vector(%f, %f, %f), 300.0) is True\n"
		"assert build.is_navigation_data_ready_in_radius(world, unreal.Vector(100000.0, 100000.0, 0.0), 300.0) is False\n"
		"try:\n"
		"    build.is_navigation_data_ready_in_radius(world, unreal.Vector(0.0, 0.0, 0.0), 0.0)\n"
		"except RuntimeError:\n"
		"    pass\n"
		"else:\n"
		"    raise AssertionError('a zero radius raises')\n"), Origin.X, Origin.Y, Origin.Z));

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEditorSubsystem_ReadinessRaises,
	"System.Navigation.Scripting.Build.ReadinessQueriesRaise",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationEditorSubsystem_ReadinessRaises::RunTest(const FString& Parameters)
{
	{
		FString Error = CaptureScriptError([]()
		{
			UNavigationEditorSubsystem::IsNavigationDataReadyInRadius(nullptr, FVector::ZeroVector, 100.0);
		});
		TestTrue(TEXT("A null world raises"), Error.Contains(TEXT("World must not be null")));
		Error = CaptureScriptError([]()
		{
			UNavigationEditorSubsystem::IsNavigationDataReadyAlongSegment(nullptr, FVector::ZeroVector, FVector(100.0, 0.0, 0.0), 100.0);
		});
		TestTrue(TEXT("A null world raises for a segment"), Error.Contains(TEXT("World must not be null")));
	}

	{
		const FScopedBlankWorld Blank(TEXT("NavigationEditorSubsystemBlankWorld"));
		UWorld* World = Blank.World;
		FString Error = CaptureScriptError([World]()
		{
			UNavigationEditorSubsystem::IsNavigationDataReadyInRadius(World, FVector::ZeroVector, 100.0);
		});
		TestTrue(TEXT("No navigation system raises"), Error.Contains(TEXT("has no navigation system")));
		Error = CaptureScriptError([World]()
		{
			UNavigationEditorSubsystem::IsNavigationDataReadyAlongSegment(World, FVector::ZeroVector, FVector(100.0, 0.0, 0.0), 100.0);
		});
		TestTrue(TEXT("No navigation system raises for a segment"), Error.Contains(TEXT("has no navigation system")));
	}

	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return Environment.bSkipped;
	}
	UWorld* World = Environment.World;
	const FVector Origin = Environment.NavMeshOrigin;

	FString Error = CaptureScriptError([World, &Origin]()
	{
		UNavigationEditorSubsystem::IsNavigationDataReadyInRadius(World, Origin, 0.0);
	});
	TestTrue(TEXT("Radius 0 raises"), Error.Contains(TEXT("Radius must be positive")));

	Error = CaptureScriptError([World, &Origin]()
	{
		UNavigationEditorSubsystem::IsNavigationDataReadyAlongSegment(World, Origin, Origin, -1.0);
	});
	TestTrue(TEXT("Negative radius raises"), Error.Contains(TEXT("Radius must be positive")));

	Error = CaptureScriptError([World, &Origin]()
	{
		UNavigationEditorSubsystem::IsNavigationDataReadyInRadius(World, Origin, 100.0, TEXT("NoSuchAgent"));
	});
	TestTrue(TEXT("Unknown agent raises and lists the supported agents")
		, Error.Contains(TEXT("'NoSuchAgent' is not supported")) && Error.Contains(TEXT("Default")));

	Error = CaptureScriptError([World, &Origin]()
	{
		UNavigationEditorSubsystem::IsNavigationDataReadyAlongSegment(World, Origin, Origin + FVector(100.0, 0.0, 0.0), 100.0, TEXT("NoSuchAgent"));
	});
	TestTrue(TEXT("Unknown agent raises for a segment"), Error.Contains(TEXT("'NoSuchAgent' is not supported")));

	Error = CaptureScriptError([World]()
	{
		UNavigationEditorSubsystem::IsNavigationDataReadyInRadius(World, FVector(std::numeric_limits<double>::quiet_NaN(), 0.0, 0.0), 100.0);
	});
	TestTrue(TEXT("A non-finite location raises"), Error.Contains(TEXT("must be finite")));

	Error = CaptureScriptError([World, &Origin]()
	{
		UNavigationEditorSubsystem::IsNavigationDataReadyInRadius(World, Origin, std::numeric_limits<double>::infinity());
	});
	TestTrue(TEXT("An infinite radius raises"), Error.Contains(TEXT("positive and finite")));

	Error = CaptureScriptError([World, &Origin]()
	{
		UNavigationEditorSubsystem::IsNavigationDataReadyAlongSegment(World, Origin, FVector(std::numeric_limits<double>::quiet_NaN(), 0.0, 0.0)
			, 100.0);
	});
	TestTrue(TEXT("A non-finite segment end raises"), Error.Contains(TEXT("must be finite")));

	Error = CaptureScriptError([World, &Origin]()
	{
		UNavigationEditorSubsystem::IsNavigationDataReadyAlongSegment(World, FVector(std::numeric_limits<double>::quiet_NaN(), 0.0, 0.0), Origin
			, 100.0);
	});
	TestTrue(TEXT("A non-finite segment start raises"), Error.Contains(TEXT("must be finite")));

	Error = CaptureScriptError([World, &Origin]()
	{
		UNavigationEditorSubsystem::IsNavigationDataReadyAlongSegment(World, Origin, Origin + FVector(1.0e12, 0.0, 0.0), 100.0);
	});
	TestTrue(TEXT("A segment spanning more tiles than the navmesh allows raises"), Error.Contains(TEXT("navmesh tiles")));

	// finite inputs whose box overflows to infinity pass the entry checks and stop at the shared extents check
	Error = CaptureScriptError([World]()
	{
		constexpr double Huge = std::numeric_limits<double>::max();
		UNavigationEditorSubsystem::IsNavigationDataReadyInRadius(World, FVector(Huge, 0.0, 0.0), Huge);
	});
	TestTrue(TEXT("A box that overflows raises"), Error.Contains(TEXT("Query extents must be finite")));

	// a zero tile size
	{
		const float TileSize = Environment.NavMesh->TileSizeUU;
		Environment.NavMesh->TileSizeUU = 0.0f;
		Error = CaptureScriptError([World, &Origin]()
		{
			UNavigationEditorSubsystem::IsNavigationDataReadyInRadius(World, Origin, 100.0);
		});
		Environment.NavMesh->TileSizeUU = TileSize;
		TestTrue(TEXT("A navmesh without a tile size raises"), Error.Contains(TEXT("has no valid tile size")));
	}

	// a supported agent whose navigation data is gone; the system keeps its default data pointer after unregistering
	Environment.NavSys->UnregisterNavData(Environment.NavMesh);
	Error = CaptureScriptError([World, &Origin]()
	{
		UNavigationEditorSubsystem::IsNavigationDataReadyInRadius(World, Origin, 100.0, TEXT("Default"));
	});
	TestTrue(TEXT("A supported agent without navigation data raises"), Error.Contains(TEXT("No navigation data is registered for agent 'Default'")));

	Error = CaptureScriptError([World, &Origin]()
	{
		UNavigationEditorSubsystem::IsNavigationDataReadyInRadius(World, Origin, 100.0);
	});
	TestTrue(TEXT("The default agent without registered data raises")
		, Error.Contains(TEXT("No navigation data is registered for agent '(default)'")));

	return !HasAnyErrors();
}

#endif // WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR
