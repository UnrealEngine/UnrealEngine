// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_EDITOR

#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ScopeExit.h"
#include "NavigationScriptingTestUtils.h"
#include "Scripting/NavigationEditorSubsystem.h"
#include "UObject/Package.h"

using UE::Navigation::ScriptingTestUtils::CaptureScriptError;
using UE::Navigation::ScriptingTestUtils::FScopedCleanedUpWorld;
using UE::Navigation::ScriptingTestUtils::RunPython;

namespace UE::Navigation::BuildSubsystemTests
{

// Opens a new blank map without the save prompt, as the World Partition subsystem tests do
static UWorld* NewMap(const bool bPartitioned)
{
	UE::FUnattendedScriptScope UnattendedScriptGuard;
	return GEditor->NewMap(bPartitioned);
}

// Runs CleanWorldPartitionNavigation when bClean is set, BuildWorldPartitionNavigation otherwise, and returns its script error
static FString CaptureWorldPartitionError(UWorld* World, const bool bClean)
{
	return CaptureScriptError([World, bClean]()
	{
		if (bClean)
		{
			UNavigationEditorSubsystem::CleanWorldPartitionNavigation(World);
		}
		else
		{
			UNavigationEditorSubsystem::BuildWorldPartitionNavigation(World);
		}
	});
}

// Sets the variable for the scope at its current priority, as FTestConsoleVariable does, so the test leaves the priority as it found it
struct FScopedPartitionedBuildFromEditor
{
	FScopedPartitionedBuildFromEditor(IConsoleVariable& InVariable, const bool bEnabled)
		: Variable(InVariable)
		, bSaved(InVariable.GetBool())
	{
		Variable.SetWithCurrentPriority(bEnabled);
	}

	~FScopedPartitionedBuildFromEditor()
	{
		Variable.SetWithCurrentPriority(bSaved);
	}

	// UnrealEd registers the variable through a file-scope FAutoConsoleVariableRef, so it lives until static destruction
	IConsoleVariable& Variable;
	const bool bSaved;
};


// The refusals BuildWorldPartitionNavigation and CleanWorldPartitionNavigation share, for worlds other than the open partitioned one
static void TestWorldPartitionRefusesOtherWorlds(FAutomationTestBase& Test, const bool bClean)
{
	// the module is loaded with the default editor modules, so the subsystem exists before any script runs
	Test.TestNotNull(TEXT("The navigation editor subsystem exists"), GEditor->GetEditorSubsystem<UNavigationEditorSubsystem>());

	Test.TestTrue(TEXT("Null world raises"), CaptureWorldPartitionError(nullptr, bClean).Contains(TEXT("must not be null")));

	{
		UWorld* GameWorld = UWorld::CreateWorld(EWorldType::Game, false, TEXT("NavigationEditorSubsystemWorldPartitionGameWorld"));
		if (!Test.TestNotNull(TEXT("The game world is created"), GameWorld))
		{
			return;
		}
		Test.TestTrue(TEXT("Game world raises"), CaptureWorldPartitionError(GameWorld, bClean).Contains(TEXT("isn't an editor world")));
		GameWorld->DestroyWorld(false);
		GameWorld->RemoveFromRoot();
	}

	{
		// the builder unloads the open world and reopens the given one, so another editor world is refused before anything changes
		UWorld* WorldNotOpen = UWorld::CreateWorld(EWorldType::Editor, false, TEXT("NavigationEditorSubsystemWorldPartitionWorldNotOpen"));
		if (!Test.TestNotNull(TEXT("The editor world is created"), WorldNotOpen))
		{
			return;
		}
		Test.TestTrue(TEXT("Editor world not open in the editor raises")
			, CaptureWorldPartitionError(WorldNotOpen, bClean).Contains(TEXT("isn't the world open in the editor")));
		WorldNotOpen->DestroyWorld(false);
		WorldNotOpen->RemoveFromRoot();
	}

	UWorld* BlankMap = NewMap(/*bPartitioned*/ false);
	if (!Test.TestNotNull(TEXT("The blank map is open"), BlankMap))
	{
		return;
	}
	Test.TestTrue(TEXT("Non-partitioned open map raises"), CaptureWorldPartitionError(BlankMap, bClean).Contains(TEXT("is not partitioned")));

	{
		const FScopedCleanedUpWorld CleanedUp(EWorldType::Editor, TEXT("NavigationEditorSubsystemWorldPartitionCleanedUpWorld"));
		if (Test.TestTrue(TEXT("The world reads as cleaned up"), CleanedUp.World->IsCleanedUp()))
		{
			Test.TestTrue(TEXT("A world being torn down raises")
				, CaptureWorldPartitionError(CleanedUp.World, bClean).Contains(TEXT("being torn down")));
		}
	}

	// the Python surface: a static call on the editor subsystem class, no instance needed
	RunPython(Test, FString::Printf(TEXT(
		"world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()\n"
		"try:\n"
		"    unreal.NavigationEditorSubsystem.%s(world)\n"
		"except RuntimeError as error:\n"
		"    assert 'is not partitioned' in str(error), str(error)\n"
		"else:\n"
		"    raise AssertionError('a non-partitioned map raises')\n")
		, bClean ? TEXT("clean_world_partition_navigation") : TEXT("build_world_partition_navigation")));
}

// The refusals for the open partitioned map: the console variable gate, Play In Editor, and the World Partition module's own refusal
static void TestWorldPartitionRelaysTheModuleRefusal(FAutomationTestBase& Test, const bool bClean)
{
	ON_SCOPE_EXIT
	{
		NewMap(/*bPartitioned*/ false);
	};

	IConsoleVariable* PartitionedBuildCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("ai.nav.bNavmeshAllowPartitionedBuildingFromEditor"));
	if (!Test.TestNotNull(TEXT("The partitioned-build console variable is registered"), PartitionedBuildCVar))
	{
		return;
	}
	UWorld* PartitionedMap = NewMap(/*bPartitioned*/ true);
	if (!Test.TestNotNull(TEXT("The partitioned map is open"), PartitionedMap)
		|| !Test.TestTrue(TEXT("The new map is partitioned"), PartitionedMap->IsPartitionedWorld()))
	{
		return;
	}

	{
		// the variable the menu reads before choosing this build; off, the raise names it
		FScopedPartitionedBuildFromEditor PartitionedBuildOff(*PartitionedBuildCVar, false);
		Test.TestTrue(TEXT("The gate raise names the console variable")
			, CaptureWorldPartitionError(PartitionedMap, bClean).Contains(TEXT("ai.nav.bNavmeshAllowPartitionedBuildingFromEditor")));
	}

	FScopedPartitionedBuildFromEditor PartitionedBuildOn(*PartitionedBuildCVar, true);
	{
		// a bare PIE context is enough: the check reads context types only
		UWorld* PlayWorld = UWorld::CreateWorld(EWorldType::PIE, false, TEXT("NavigationEditorSubsystemWorldPartitionPlayWorld"));
		if (!Test.TestNotNull(TEXT("The play world is created"), PlayWorld))
		{
			return;
		}
		GEngine->CreateNewWorldContext(EWorldType::PIE).SetCurrentWorld(PlayWorld);
		const FString Error = CaptureWorldPartitionError(PartitionedMap, bClean);
		GEngine->DestroyWorldContext(PlayWorld);
		PlayWorld->DestroyWorld(false);
		PlayWorld->RemoveFromRoot();
		Test.TestTrue(TEXT("A Play In Editor context raises"), Error.Contains(TEXT("during Play In Editor")));
	}

	// every navigation precondition holds, so the refusal is the World Partition module's, over the package dirtied here
	UPackage* UnsavedPackage = CreatePackage(TEXT("/Game/NavigationTests/WorldPartitionBuildUnsavedPackage"));
	if (!Test.TestNotNull(TEXT("The package to dirty is created"), UnsavedPackage))
	{
		return;
	}
	UnsavedPackage->MarkPackageDirty();
	ON_SCOPE_EXIT
	{
		UnsavedPackage->SetDirtyFlag(false);
		UnsavedPackage->MarkAsGarbage();
	};
	const FString Error = CaptureWorldPartitionError(PartitionedMap, bClean);
	Test.TestTrue(TEXT("The module's refusal names the unsaved packages"), Error.Contains(TEXT("unsaved packages")));
	Test.TestTrue(TEXT("The dirtied package is named"), Error.Contains(TEXT("WorldPartitionBuildUnsavedPackage")));
}

} // namespace UE::Navigation::BuildSubsystemTests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEditorSubsystem_WorldPartitionBuildRefusesOtherWorlds,
	"System.Navigation.Scripting.Build.WorldPartitionRefusesOtherWorlds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationEditorSubsystem_WorldPartitionBuildRefusesOtherWorlds::RunTest(const FString& Parameters)
{
	UE::Navigation::BuildSubsystemTests::TestWorldPartitionRefusesOtherWorlds(*this, /*bClean*/ false);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEditorSubsystem_WorldPartitionCleanRefusesOtherWorlds,
	"System.Navigation.Scripting.Build.WorldPartitionCleanRefusesOtherWorlds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationEditorSubsystem_WorldPartitionCleanRefusesOtherWorlds::RunTest(const FString& Parameters)
{
	UE::Navigation::BuildSubsystemTests::TestWorldPartitionRefusesOtherWorlds(*this, /*bClean*/ true);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEditorSubsystem_WorldPartitionBuildRelaysTheModuleRefusal,
	"System.Navigation.Scripting.Build.WorldPartitionRelaysTheModuleRefusal",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationEditorSubsystem_WorldPartitionBuildRelaysTheModuleRefusal::RunTest(const FString& Parameters)
{
	UE::Navigation::BuildSubsystemTests::TestWorldPartitionRelaysTheModuleRefusal(*this, /*bClean*/ false);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEditorSubsystem_WorldPartitionCleanRelaysTheModuleRefusal,
	"System.Navigation.Scripting.Build.WorldPartitionCleanRelaysTheModuleRefusal",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationEditorSubsystem_WorldPartitionCleanRelaysTheModuleRefusal::RunTest(const FString& Parameters)
{
	UE::Navigation::BuildSubsystemTests::TestWorldPartitionRelaysTheModuleRefusal(*this, /*bClean*/ true);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEditorSubsystem_WorldPartitionBuilderArgs,
	"System.Navigation.Scripting.Build.WorldPartitionBuilderArgs",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationEditorSubsystem_WorldPartitionBuilderArgs::RunTest(const FString& Parameters)
{
	using UE::NavigationEditor::MakeWorldPartitionNavigationBuilderArgs;
	TestEqual(TEXT("The build runs the builder without -CleanPackages"), MakeWorldPartitionNavigationBuilderArgs(TEXT("Plastic SCM"), false)
		, FString(TEXT("-AllowCommandletRendering -SCCProvider=\"Plastic SCM\"")));
	TestEqual(TEXT("The clean runs the builder with -CleanPackages"), MakeWorldPartitionNavigationBuilderArgs(TEXT("Plastic SCM"), true)
		, FString(TEXT("-AllowCommandletRendering -SCCProvider=\"Plastic SCM\" -CleanPackages")));
	return !HasAnyErrors();
}

#endif // WITH_AUTOMATION_TESTS && WITH_EDITOR
