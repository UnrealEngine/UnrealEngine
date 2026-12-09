// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR

#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/WorldSettings.h"
#include "NavMesh/NavMeshBoundsVolume.h"
#include "NavMesh/RecastNavMesh.h"
#include "NavigationBuildTestCompletionListener.h"
#include "NavigationBuildTestGenerationListener.h"
#include "NavigationEditorTestEnvironment.h"
#include "NavigationScriptingTestUtils.h"
#include "NavigationSystem.h"
#include "Scripting/NavigationBuildResult.h"
#include "Scripting/NavigationEditorSubsystem.h"
#include "UObject/StrongObjectPtr.h"

using UE::Navigation::NavMeshTestUtils::FNavMeshTestEnvironment;

namespace UE::Navigation::BuildSubsystemTests
{

const FNavigationDataBuildReport* FindReport(const FNavigationBuildReport& Report, const FName AgentName)
{
	return Report.NavData.FindByPredicate([AgentName](const FNavigationDataBuildReport& Entry) { return Entry.AgentName == AgentName; });
}

} // namespace UE::Navigation::BuildSubsystemTests

using UE::Navigation::BuildSubsystemTests::FindReport;
using UE::Navigation::ScriptingTestUtils::FScopedBlankWorld;
using UE::Navigation::ScriptingTestUtils::FScopedCleanedUpWorld;
using UE::Navigation::ScriptingTestUtils::TickDeltaSeconds;

//----------------------------------------------------------------------//
// BuildNavigation success paths
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEditorSubsystem_BuildNavigation,
	"System.Navigation.Scripting.Build.BuildNavigationCompletes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationEditorSubsystem_BuildNavigation::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return Environment.bSkipped;
	}
	UWorld* World = Environment.World;

	const TStrongObjectPtr<UAsyncFunctionResultNavigationBuild> Result(UNavigationEditorSubsystem::BuildNavigation(World));
	if (!TestNotNull(TEXT("A result is returned"), Result.Get()))
	{
		return false;
	}
	TestTrue(TEXT("The build is complete on return"), Result->bIsComplete);
	TestTrue(TEXT("The build completed without error"), Result->Error.IsEmpty());
	TestEqual(TEXT("No baking volumes"), Result->Value.NumBakingVolumes, 0);
	TestTrue(TEXT("Duration is recorded"), Result->Value.DurationSeconds > 0.0);
	const FNavigationDataBuildReport* DefaultReport = FindReport(Result->Value, TEXT("Default"));
	if (TestNotNull(TEXT("The default agent is reported"), DefaultReport))
	{
		TestTrue(TEXT("The default navmesh was rebuilt"), DefaultReport->bRebuilt);
		TestEqual(TEXT("The report names the navmesh"), DefaultReport->NavDataName, Environment.NavMesh->GetName());
		TestFalse(TEXT("Not restricted to active tiles"), DefaultReport->bRestrictedToActiveTiles);
	}
	TestEqual(TEXT("No build tasks remain"), Environment.NavSys->GetNumRemainingBuildTasks(), 0);
	TestTrue(TEXT("Tiles exist"), Environment.NavMesh->GetNumActiveTiles() > 0);

	const TStrongObjectPtr<UAsyncFunctionResultNavigationBuild> Second(UNavigationEditorSubsystem::BuildNavigation(World));
	TestTrue(TEXT("A later build completes"), Second->bIsComplete && Second->Error.IsEmpty());

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEditorSubsystem_BuildNavigationBounded,
	"System.Navigation.Scripting.Build.BuildNavigationReportsBoundedBuild",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationEditorSubsystem_BuildNavigationBounded::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return Environment.bSkipped;
	}

	// with build bounds set, RebuildAll skips every navigation data and the report says so
	const FBox BuildBounds(FVector(-500.0, -500.0, -100.0), FVector(500.0, 500.0, 500.0));
	Environment.NavSys->SetBuildBounds(BuildBounds);
	const TStrongObjectPtr<UAsyncFunctionResultNavigationBuild> Bounded(UNavigationEditorSubsystem::BuildNavigation(Environment.World));
	if (TestTrue(TEXT("A bounded build completes"), Bounded->bIsComplete && Bounded->Error.IsEmpty()))
	{
		const FNavigationDataBuildReport* BoundedReport = FindReport(Bounded->Value, TEXT("Default"));
		TestTrue(TEXT("Build bounds skip the full rebuild"), BoundedReport && !BoundedReport->bRebuilt);
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEditorSubsystem_BuildNavigationCompletionListener,
	"System.Navigation.Scripting.Build.BuildNavigationAcceptsBuildFromCompletionListener",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationEditorSubsystem_BuildNavigationCompletionListener::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return Environment.bSkipped;
	}
	UWorld* World = Environment.World;

	// the result completes inside BuildNavigation, so the listener goes on a first result and starts its build from a second one's broadcast
	const TStrongObjectPtr<UNavigationBuildTestCompletionListener> Listener(NewObject<UNavigationBuildTestCompletionListener>());
	Listener->World = World;
	const TStrongObjectPtr<UAsyncFunctionResultNavigationBuild> Pending(NewObject<UAsyncFunctionResultNavigationBuild>());
	Pending->OnCompleted.AddDynamic(Listener.Get(), &UNavigationBuildTestCompletionListener::OnCompleted);
	Pending->SetValue(FNavigationBuildReport());
	if (TestNotNull(TEXT("The listener started a build"), Listener->Next.Get()))
	{
		TestTrue(TEXT("The listener's build completes"), Listener->Next->bIsComplete && Listener->Next->Error.IsEmpty());
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEditorSubsystem_BuildNavigationWhileLocked,
	"System.Navigation.Scripting.Build.BuildNavigationCompletesWithEditorUpdatesOff",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationEditorSubsystem_BuildNavigationWhileLocked::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return Environment.bSkipped;
	}
	UWorld* World = Environment.World;

	// Build() ignores this lock, as Build Paths does
	Environment.NavSys->AddNavigationBuildLock(ENavigationBuildLock::NoUpdateInEditor);
	const TStrongObjectPtr<UAsyncFunctionResultNavigationBuild> Result(UNavigationEditorSubsystem::BuildNavigation(World));
	TestTrue(TEXT("The build completes while editor updates are off"), Result->bIsComplete && Result->Error.IsEmpty());
	TestEqual(TEXT("No build tasks remain"), Environment.NavSys->GetNumRemainingBuildTasks(), 0);
	Environment.NavSys->RemoveNavigationBuildLock(ENavigationBuildLock::NoUpdateInEditor, UNavigationSystemV1::ELockRemovalRebuildAction::NoRebuild);

	// an editor world pauses through the world settings' pauser, not bDebugPauseExecution
	APlayerState* Pauser = Environment.World->SpawnActor<APlayerState>();
	Environment.World->GetWorldSettings()->SetPauserPlayerState(Pauser);
	if (TestTrue(TEXT("The world is paused"), Environment.World->IsPaused()))
	{
		const TStrongObjectPtr<UAsyncFunctionResultNavigationBuild> Paused(UNavigationEditorSubsystem::BuildNavigation(World));
		TestTrue(TEXT("The build completes while the world is paused"), Paused->bIsComplete && Paused->Error.IsEmpty());
	}
	Environment.World->GetWorldSettings()->SetPauserPlayerState(nullptr);
	Environment.World->DestroyActor(Pauser);

	return !HasAnyErrors();
}

//----------------------------------------------------------------------//
// BuildNavigation failure paths
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEditorSubsystem_BuildNavigationFailsForNullWorld,
	"System.Navigation.Scripting.Build.BuildNavigationFailsForNullWorld",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationEditorSubsystem_BuildNavigationFailsForNullWorld::RunTest(const FString& Parameters)
{
	const TStrongObjectPtr<UAsyncFunctionResultNavigationBuild> Result(UNavigationEditorSubsystem::BuildNavigation(nullptr));
	TestTrue(TEXT("A null world fails"), Result->bIsComplete && Result->Error.Contains(TEXT("World must not be null")));
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEditorSubsystem_BuildNavigationFailsWithoutNavigationSystem,
	"System.Navigation.Scripting.Build.BuildNavigationFailsWithoutNavigationSystem",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationEditorSubsystem_BuildNavigationFailsWithoutNavigationSystem::RunTest(const FString& Parameters)
{
	const FScopedBlankWorld Blank(TEXT("NavigationEditorSubsystemBlankWorld"));
	const TStrongObjectPtr<UAsyncFunctionResultNavigationBuild> Result(UNavigationEditorSubsystem::BuildNavigation(Blank.World));
	TestTrue(TEXT("No navigation system fails"), Result->bIsComplete && Result->Error.Contains(TEXT("has no navigation system")));
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEditorSubsystem_BuildNavigationFailsForCleanedUpWorld,
	"System.Navigation.Scripting.Build.BuildNavigationFailsForCleanedUpWorld",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationEditorSubsystem_BuildNavigationFailsForCleanedUpWorld::RunTest(const FString& Parameters)
{
	const FScopedCleanedUpWorld CleanedUp(EWorldType::Game, TEXT("NavigationEditorSubsystemCleanedUpWorld"));
	if (TestTrue(TEXT("The world reads as cleaned up"), CleanedUp.World->IsCleanedUp()))
	{
		const TStrongObjectPtr<UAsyncFunctionResultNavigationBuild> Result(UNavigationEditorSubsystem::BuildNavigation(CleanedUp.World));
		TestTrue(TEXT("A world being torn down fails"), Result->bIsComplete && Result->Error.Contains(TEXT("being torn down")));
	}
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEditorSubsystem_BuildNavigationFailsWhileCustomLocked,
	"System.Navigation.Scripting.Build.BuildNavigationFailsWhileCustomLocked",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationEditorSubsystem_BuildNavigationFailsWhileCustomLocked::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return Environment.bSkipped;
	}

	Environment.NavSys->AddNavigationBuildLock(ENavigationBuildLock::Custom);
	{
		const TStrongObjectPtr<UAsyncFunctionResultNavigationBuild> Result(UNavigationEditorSubsystem::BuildNavigation(Environment.World));
		TestTrue(TEXT("A custom lock fails and is named"), Result->bIsComplete && Result->Error.Contains(TEXT("Custom")));
	}
	Environment.NavSys->RemoveNavigationBuildLock(ENavigationBuildLock::Custom, UNavigationSystemV1::ELockRemovalRebuildAction::NoRebuild);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEditorSubsystem_BuildNavigationFailsWithNowhereToBuild,
	"System.Navigation.Scripting.Build.BuildNavigationFailsWithNowhereToBuild",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationEditorSubsystem_BuildNavigationFailsWithNowhereToBuild::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return Environment.bSkipped;
	}

	// nowhere to build: remove the only bounds volume
	for (TActorIterator<ANavMeshBoundsVolume> It(Environment.World); It; ++It)
	{
		Environment.World->DestroyActor(*It);
	}
	GFrameCounter++;
	Environment.NavSys->Tick(TickDeltaSeconds);
	const TStrongObjectPtr<UAsyncFunctionResultNavigationBuild> Result(UNavigationEditorSubsystem::BuildNavigation(Environment.World));
	TestTrue(TEXT("Nowhere to build fails"), Result->bIsComplete && Result->Error.Contains(TEXT("No NavMeshBoundsVolume")));

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEditorSubsystem_BuildNavigationFromGenerationListenerWhileBuilding,
	"System.Navigation.Scripting.Build.BuildNavigationFromGenerationListenerRefusedWhileBuilding",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationEditorSubsystem_BuildNavigationFromGenerationListenerWhileBuilding::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return Environment.bSkipped;
	}

	// the listener starts a build from the generation-finished broadcast of this build
	const TStrongObjectPtr<UNavigationBuildTestGenerationListener> Listener(NewObject<UNavigationBuildTestGenerationListener>());
	Listener->World = Environment.World;
	Environment.NavSys->OnNavigationGenerationFinishedDelegate.AddDynamic(Listener.Get()
		, &UNavigationBuildTestGenerationListener::OnGenerationFinished);
	const TStrongObjectPtr<UAsyncFunctionResultNavigationBuild> Result(UNavigationEditorSubsystem::BuildNavigation(Environment.World));
	Environment.NavSys->OnNavigationGenerationFinishedDelegate.RemoveDynamic(Listener.Get()
		, &UNavigationBuildTestGenerationListener::OnGenerationFinished);

	TestTrue(TEXT("The build completes"), Result->bIsComplete && Result->Error.IsEmpty());
	TestTrue(TEXT("The listener was called during the build"), Listener->NumCalls > 0);
	if (TestNotNull(TEXT("The listener got a result"), Listener->Next.Get()))
	{
		TestTrue(TEXT("A nested build is refused"), Listener->Next->bIsComplete && Listener->Next->Error.Contains(TEXT("already in progress")));
	}
	return !HasAnyErrors();
}

#endif // WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR
