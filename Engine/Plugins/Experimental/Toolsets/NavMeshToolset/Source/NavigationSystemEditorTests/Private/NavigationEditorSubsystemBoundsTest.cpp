// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR

#include "Engine/World.h"
#include "EngineUtils.h"
#include "NavMesh/NavMeshBoundsVolume.h"
#include "NavigationEditorTestEnvironment.h"
#include "NavigationScriptingTestUtils.h"
#include "NavigationSystem.h"
#include "Scripting/NavigationEditorSubsystem.h"

using UE::Navigation::NavMeshTestUtils::FNavMeshTestEnvironment;
using UE::Navigation::ScriptingTestUtils::CaptureScriptError;
using UE::Navigation::ScriptingTestUtils::FindVolumeBounds;
using UE::Navigation::ScriptingTestUtils::FScopedBlankWorld;
using UE::Navigation::ScriptingTestUtils::TickDeltaSeconds;

//----------------------------------------------------------------------//
// UpdateNavigationBounds
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEditorSubsystem_UpdateNavigationBounds,
	"System.Navigation.Scripting.Build.UpdateNavigationBoundsFollowsScriptedScale",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationEditorSubsystem_UpdateNavigationBounds::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return Environment.bSkipped;
	}
	ANavMeshBoundsVolume* Volume = nullptr;
	if (TActorIterator<ANavMeshBoundsVolume> It(Environment.World); It)
	{
		Volume = *It;
	}
	if (!TestNotNull(TEXT("The environment has a bounds volume"), Volume))
	{
		return false;
	}
	const FNavigationBounds* Before = FindVolumeBounds(Environment.NavSys, Volume);
	if (!TestNotNull(TEXT("The volume's bounds are registered"), Before))
	{
		return false;
	}
	const FBox BoxBefore = Before->AreaBox;

	// a scripted scale notifies nobody: the registered bounds stay as they were until the update is requested
	const FVector ScriptedScale(2.0, 2.0, 1.0);
	Volume->SetActorScale3D(ScriptedScale);
	GFrameCounter++;
	Environment.NavSys->Tick(TickDeltaSeconds);
	const FNavigationBounds* Stale = FindVolumeBounds(Environment.NavSys, Volume);
	if (TestNotNull(TEXT("The volume stays registered after a scripted scale"), Stale))
	{
		TestEqual(TEXT("A scripted scale alone leaves the registered bounds stale"), Stale->AreaBox, BoxBefore);
	}

	const FString Error = CaptureScriptError([Volume]()
	{
		UNavigationEditorSubsystem::UpdateNavigationBounds(Volume);
	});
	TestTrue(TEXT("Updating a volume of this world raises nothing"), Error.IsEmpty());
	GFrameCounter++;
	Environment.NavSys->Tick(TickDeltaSeconds);
	const FNavigationBounds* After = FindVolumeBounds(Environment.NavSys, Volume);
	if (TestNotNull(TEXT("The volume's bounds are still registered"), After))
	{
		// the box doubles in X; anything short of that is a stale or partial update
		constexpr double MinGrowthFactor = 1.5;
		TestTrue(TEXT("The registered bounds grew with the scale"), After->AreaBox.GetSize().X > BoxBefore.GetSize().X * MinGrowthFactor);
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEditorSubsystem_UpdateNavigationBoundsRaises,
	"System.Navigation.Scripting.Build.UpdateNavigationBoundsRaises",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationEditorSubsystem_UpdateNavigationBoundsRaises::RunTest(const FString& Parameters)
{
	{
		// the world comes from the volume, so a volume of a world without a navigation system is the way to reach that raise
		const FScopedBlankWorld Blank(TEXT("NavigationEditorSubsystemBoundsBlankWorld"));
		ANavMeshBoundsVolume* BlankVolume = Blank.World->SpawnActor<ANavMeshBoundsVolume>();
		if (TestNotNull(TEXT("The blank world spawned a volume"), BlankVolume))
		{
			const FString Error = CaptureScriptError([BlankVolume]()
			{
				UNavigationEditorSubsystem::UpdateNavigationBounds(BlankVolume);
			});
			TestTrue(TEXT("No navigation system raises"), Error.Contains(TEXT("has no navigation system")));
		}
	}

	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return Environment.bSkipped;
	}

	FString Error = CaptureScriptError([]()
	{
		UNavigationEditorSubsystem::UpdateNavigationBounds(nullptr);
	});
	TestTrue(TEXT("Null raises"), Error.Contains(TEXT("must not be null")));

	// the class default object is a valid volume with no world
	Error = CaptureScriptError([]()
	{
		UNavigationEditorSubsystem::UpdateNavigationBounds(GetMutableDefault<ANavMeshBoundsVolume>());
	});
	TestTrue(TEXT("A volume outside any world raises"), Error.Contains(TEXT("is not in a world")));

	// a destroyed volume is still a valid pointer until the next garbage collection
	ANavMeshBoundsVolume* Destroyed = Environment.World->SpawnActor<ANavMeshBoundsVolume>();
	if (TestNotNull(TEXT("The volume to destroy is spawned"), Destroyed)
		&& TestTrue(TEXT("The volume is destroyed"), Environment.World->DestroyActor(Destroyed)))
	{
		Error = CaptureScriptError([Destroyed]()
		{
			UNavigationEditorSubsystem::UpdateNavigationBounds(Destroyed);
		});
		TestTrue(TEXT("A destroyed volume raises"), Error.Contains(TEXT("destroyed")));
	}

	return !HasAnyErrors();
}

#endif // WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR
