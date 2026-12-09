// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR

#include "ActorFactories/ActorFactory.h"
#include "Builders/CubeBuilder.h"
#include "Engine/World.h"
#include "NavMesh/NavigationBakingVolume.h"
#include "NavMesh/RecastNavMesh.h"
#include "NavigationEditorTestEnvironment.h"
#include "NavigationScriptingTestUtils.h"
#include "NavigationSystem.h"
#include "Scripting/NavigationBuildResult.h"
#include "Scripting/NavigationEditorSubsystem.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

using UE::Navigation::NavMeshTestUtils::FNavMeshTestEnvironment;
using UE::Navigation::ScriptingTestUtils::CaptureScriptError;
using UE::Navigation::ScriptingTestUtils::FScopedBlankWorld;
using UE::Navigation::ScriptingTestUtils::FScopedCleanedUpWorld;
using UE::Navigation::ScriptingTestUtils::FScopedUninitializedWorld;

namespace UE::Navigation::BuildSubsystemTests
{

constexpr double RecreateProbeRadius = 100.0;

// Replaces UNavigationSystemV1's CDO SupportedAgents for the scope; a recreated system of that class, not of a configured subclass,
// copies its agents from that CDO.
struct FScopedNavigationSystemDefaultAgents
{
	explicit FScopedNavigationSystemDefaultAgents(const TArray<FNavDataConfig>& Agents)
		: Property(CastFieldChecked<FArrayProperty>(UNavigationSystemV1::StaticClass()->FindPropertyByName(TEXT("SupportedAgents"))))
		, SavedAgents(GetMutableDefault<UNavigationSystemV1>()->GetSupportedAgents())
	{
		Property->CopyCompleteValue(Property->ContainerPtrToValuePtr<void>(GetMutableDefault<UNavigationSystemV1>()), &Agents);
	}

	~FScopedNavigationSystemDefaultAgents()
	{
		Property->CopyCompleteValue(Property->ContainerPtrToValuePtr<void>(GetMutableDefault<UNavigationSystemV1>()), &SavedAgents);
	}

	const FArrayProperty* Property;
	const TArray<FNavDataConfig> SavedAgents;
};

// Sets invoker-only generation on the project's navigation system class defaults for the scope, through the script wrappers;
// a recreated system copies it.
struct FScopedInvokerOnlyGeneration
{
	explicit FScopedInvokerOnlyGeneration(const bool bEnabled)
		: bSaved(UNavigationEditorSubsystem::IsNavigationGeneratedOnlyAroundInvokers())
	{
		UNavigationEditorSubsystem::SetNavigationGeneratedOnlyAroundInvokers(bEnabled);
	}

	~FScopedInvokerOnlyGeneration()
	{
		UNavigationEditorSubsystem::SetNavigationGeneratedOnlyAroundInvokers(bSaved);
	}

	const bool bSaved;
};

// Recreates through the editor subsystem and rebinds Environment to the new system and navmesh.
bool RecreateAndRebind(FAutomationTestBase& Test, FNavMeshTestEnvironment& Environment)
{
	UWorld* World = Environment.World;
	const FString Error = CaptureScriptError([World]()
	{
		UNavigationEditorSubsystem::RecreateNavigationSystem(World);
	});
	if (!Test.TestTrue(TEXT("Recreating an editor world's system raises nothing"), Error.IsEmpty()))
	{
		return false;
	}
	UNavigationSystemV1* NewNavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(Environment.World);
	if (!Test.TestNotNull(TEXT("A navigation system exists after recreation"), NewNavSys)
		|| !Test.TestNotEqual(TEXT("The navigation system was recreated"), NewNavSys, Environment.NavSys))
	{
		return false;
	}
	Environment.NavSys = NewNavSys;
	// the new system starts with the same locks the environment's own system did; released the same way
	ScriptingTestUtils::ReleaseAllBuildLocks(Environment.NavSys);
	GFrameCounter++;
	Environment.NavSys->Tick(ScriptingTestUtils::TickDeltaSeconds);
	Environment.NavMesh = Cast<ARecastNavMesh>(Environment.NavSys->GetNavDataForAgentName(TEXT("Default")));
	return Test.TestNotNull(TEXT("The default navmesh re-registered"), Environment.NavMesh);
}

} // namespace UE::Navigation::BuildSubsystemTests

using UE::Navigation::BuildSubsystemTests::FScopedInvokerOnlyGeneration;
using UE::Navigation::BuildSubsystemTests::RecreateProbeRadius;
using UE::Navigation::BuildSubsystemTests::FScopedNavigationSystemDefaultAgents;
using UE::Navigation::BuildSubsystemTests::RecreateAndRebind;

//----------------------------------------------------------------------//
// RecreateNavigationSystem picks up class defaults
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEditorSubsystem_RecreateAppliesSupportedAgents,
	"System.Navigation.Scripting.Build.RecreateNavigationSystemAppliesSupportedAgents",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationEditorSubsystem_RecreateAppliesSupportedAgents::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return Environment.bSkipped;
	}
	TestEqual(TEXT("The environment starts with one agent"), Environment.NavSys->GetSupportedAgents().Num(), 1);

	// a second agent on the class defaults, as Project Settings would write it
	TArray<FNavDataConfig> Agents;
	Agents.Add(FNavDataConfig());
	Agents.Add(FNavDataConfig(/*Radius*/ 60.f, /*Height*/ 200.f));
	Agents[1].Name = TEXT("Large");
	const FScopedNavigationSystemDefaultAgents DefaultAgents(Agents);

	if (!RecreateAndRebind(*this, Environment))
	{
		return false;
	}
	TestEqual(TEXT("The recreated system has both agents"), Environment.NavSys->GetSupportedAgents().Num(), 2);

	Environment.NavSys->Build();
	const ARecastNavMesh* Large = Cast<ARecastNavMesh>(Environment.NavSys->GetNavDataForAgentName(TEXT("Large")));
	if (TestNotNull(TEXT("The second agent has a navmesh after a build"), Large))
	{
		TestTrue(TEXT("The second navmesh has tiles"), Large->GetNumActiveTiles() > 0);
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEditorSubsystem_RecreateAppliesBakingVolumes,
	"System.Navigation.Scripting.Build.RecreateNavigationSystemAppliesBakingVolumes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationEditorSubsystem_RecreateAppliesBakingVolumes::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return Environment.bSkipped;
	}
	UWorld* World = Environment.World;

	// a baking volume over one quarter of the floor
	UCubeBuilder* CubeBuilder = NewObject<UCubeBuilder>();
	CubeBuilder->X = static_cast<float>(Environment.FloorHalfExtent.X);
	CubeBuilder->Y = static_cast<float>(Environment.FloorHalfExtent.Y);
	CubeBuilder->Z = 400.f;
	ANavigationBakingVolume* BakingVolume = Environment.World->SpawnActor<ANavigationBakingVolume>(
		FVector(Environment.FloorHalfExtent.X * 0.5, Environment.FloorHalfExtent.Y * 0.5, 0.0), FRotator::ZeroRotator);
	if (!TestNotNull(TEXT("Baking volume spawned"), BakingVolume))
	{
		return false;
	}
	UActorFactory::CreateBrushForVolumeActor(BakingVolume, CubeBuilder);

	// flag off: the volume is counted and ignored
	{
		const TStrongObjectPtr<UAsyncFunctionResultNavigationBuild> Result(UNavigationEditorSubsystem::BuildNavigation(World));
		if (TestTrue(TEXT("Build with the flag off completes"), Result->bIsComplete)
			&& TestTrue(TEXT("No error"), Result->Error.IsEmpty()))
		{
			TestEqual(TEXT("The baking volume is counted"), Result->Value.NumBakingVolumes, 1);
			TestTrue(TEXT("Nothing is restricted to active tiles")
				, Result->Value.NavData.Num() > 0 && !Result->Value.NavData[0].bRestrictedToActiveTiles);
		}
		TestTrue(TEXT("Tiles exist outside the baking volume"), UNavigationEditorSubsystem::IsNavigationDataReadyInRadius(World
			, FVector(-Environment.FloorHalfExtent.X * 0.75, -Environment.FloorHalfExtent.Y * 0.75, 0.0), RecreateProbeRadius));
	}

	// flag on the class defaults, as a script sets it, and the system recreated: the build narrows to the volume's tiles;
	// active-tile generation also needs a navmesh with runtime generation (IsUsingActiveTilesGeneration)
	const FProperty* RuntimeGenerationProperty = ANavigationData::StaticClass()->FindPropertyByName(TEXT("RuntimeGeneration"));
	if (!TestNotNull(TEXT("RuntimeGeneration is a reflected property"), RuntimeGenerationProperty)
		|| !TestNotNull(TEXT("The navmesh takes runtime generation")
			, RuntimeGenerationProperty->ImportText_InContainer(TEXT("Dynamic"), Environment.NavMesh, Environment.NavMesh, PPF_None))
		|| !TestTrue(TEXT("The navmesh supports runtime generation"), Environment.NavMesh->SupportsRuntimeGeneration()))
	{
		return false;
	}
	const FScopedInvokerOnlyGeneration InvokerOnly(true);
	TestTrue(TEXT("The project defaults report invoker-only generation"), UNavigationEditorSubsystem::IsNavigationGeneratedOnlyAroundInvokers());
	TestFalse(TEXT("The open world keeps its value until recreated"), Environment.NavSys->IsActiveTilesGenerationEnabled());
	if (!RecreateAndRebind(*this, Environment))
	{
		return false;
	}
	if (!TestTrue(TEXT("The recreated system generates only around invokers"), Environment.NavSys->IsActiveTilesGenerationEnabled()))
	{
		return false;
	}
	{
		const TStrongObjectPtr<UAsyncFunctionResultNavigationBuild> Result(UNavigationEditorSubsystem::BuildNavigation(World));
		if (TestTrue(TEXT("Build with the flag on completes"), Result->bIsComplete)
			&& TestTrue(TEXT("No error"), Result->Error.IsEmpty()))
		{
			TestEqual(TEXT("The baking volume is counted"), Result->Value.NumBakingVolumes, 1);
			TestTrue(TEXT("The build is restricted to active tiles")
				, Result->Value.NavData.Num() > 0 && Result->Value.NavData[0].bRestrictedToActiveTiles);
		}
		TestTrue(TEXT("Tiles inside the baking volume are built"), UNavigationEditorSubsystem::IsNavigationDataReadyInRadius(World
			, FVector(Environment.FloorHalfExtent.X * 0.5, Environment.FloorHalfExtent.Y * 0.5, 0.0), RecreateProbeRadius));
		// a direct call outside a script frame cannot show a raise, which would also read false
		bool bOutsideReady = true;
		const FString OutsideError = CaptureScriptError([World, &Environment, &bOutsideReady]()
		{
			bOutsideReady = UNavigationEditorSubsystem::IsNavigationDataReadyInRadius(World
				, FVector(-Environment.FloorHalfExtent.X * 0.75, -Environment.FloorHalfExtent.Y * 0.75, 0.0), RecreateProbeRadius);
		});
		TestTrue(TEXT("The outside query does not raise"), OutsideError.IsEmpty());
		TestFalse(TEXT("Tiles outside the baking volume are not built"), bOutsideReady);
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEditorSubsystem_RecreateRaises,
	"System.Navigation.Scripting.Build.RecreateNavigationSystemRaises",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationEditorSubsystem_RecreateRaises::RunTest(const FString& Parameters)
{
	{
		const FString Error = CaptureScriptError([]()
		{
			UNavigationEditorSubsystem::RecreateNavigationSystem(nullptr);
		});
		TestTrue(TEXT("A null world raises"), Error.Contains(TEXT("World must not be null")));
	}
	{
		const FScopedBlankWorld Game(TEXT("NavigationEditorSubsystemGameWorld"));
		UWorld* World = Game.World;
		const FString Error = CaptureScriptError([World]()
		{
			UNavigationEditorSubsystem::RecreateNavigationSystem(World);
		});
		TestTrue(TEXT("A game world raises"), Error.Contains(TEXT("Only an editor world")));
	}
	{
		const FScopedCleanedUpWorld CleanedUp(EWorldType::Editor, TEXT("NavigationEditorSubsystemCleanedUpWorld"));
		if (TestTrue(TEXT("The world reads as cleaned up"), CleanedUp.World->IsCleanedUp()))
		{
			UWorld* World = CleanedUp.World;
			const FString Error = CaptureScriptError([World]()
			{
				UNavigationEditorSubsystem::RecreateNavigationSystem(World);
			});
			TestTrue(TEXT("A world being torn down raises"), Error.Contains(TEXT("being torn down")));
		}
	}
	{
		const FScopedUninitializedWorld Uninitialized(TEXT("NavigationEditorSubsystemUninitializedWorld"));
		UWorld* World = Uninitialized.World;
		const FString Error = CaptureScriptError([World]()
		{
			UNavigationEditorSubsystem::RecreateNavigationSystem(World);
		});
		TestTrue(TEXT("An uninitialized world raises"), Error.Contains(TEXT("is not initialized")));
	}

	return !HasAnyErrors();
}

#endif // WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR
