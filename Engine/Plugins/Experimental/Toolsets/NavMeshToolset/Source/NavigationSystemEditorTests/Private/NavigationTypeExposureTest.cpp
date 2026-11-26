// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR

#include "Components/SplineComponent.h"
#include "GameFramework/WorldSettings.h"
#include "NavigationEditorTestEnvironment.h"
#include "NavigationScriptingTestUtils.h"
#include "NavigationSystem.h"
#include "NavSystemConfigOverride.h"
#include "SplineNavModifierComponent.h"

using UE::Navigation::NavMeshTestUtils::FNavMeshTestEnvironment;
using UE::Navigation::ScriptingTestUtils::CaptureScriptError;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationTypeExposure_UpdateNavigationWithComponentData,
	"System.Navigation.Scripting.Types.UpdateNavigationWithComponentDataRecalculatesBounds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationTypeExposure_UpdateNavigationWithComponentData::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return Environment.bSkipped;
	}

	AActor* Actor = Environment.World->SpawnActor<AActor>();
	if (!TestNotNull(TEXT("Actor spawned"), Actor))
	{
		return false;
	}
	USplineComponent* Spline = NewObject<USplineComponent>(Actor, TEXT("Spline"));
	Spline->AddSplinePoint(FVector(800.0, 0.0, 0.0), ESplineCoordinateSpace::World);
	Actor->SetRootComponent(Spline);
	Spline->RegisterComponent();

	USplineNavModifierComponent* Modifier = NewObject<USplineNavModifierComponent>(Actor, TEXT("SplineNavModifier"));
	// AttachedSpline is EditAnywhere and private in C++; set it through reflection as a script would
	FComponentReference SplineReference;
	SplineReference.PathToComponent = Spline->GetName();
	const FProperty* AttachedSplineProperty = USplineNavModifierComponent::StaticClass()->FindPropertyByName(TEXT("AttachedSpline"));
	UFunction* UpdateFunction = USplineNavModifierComponent::StaticClass()->FindFunctionByName(TEXT("UpdateNavigationWithComponentData"));
	if (!TestNotNull(TEXT("AttachedSpline property exists"), AttachedSplineProperty) || !TestNotNull(TEXT("Update function exists"), UpdateFunction))
	{
		return false;
	}
	AttachedSplineProperty->SetValue_InContainer(Modifier, &SplineReference);
	Modifier->RegisterComponent();

	// registration computed bounds for the point above; the point added now is only covered after an explicit update
	Spline->AddSplinePoint(FVector(1600.0, 0.0, 0.0), ESplineCoordinateSpace::World);
	TestFalse(TEXT("Bounds are stale before the update"), Modifier->GetNavigationBounds().IsInside(FVector(1500.0, 0.0, 0.0)));

	// the function is private in C++; scripts reach it through reflection, so the test does too
	const FString Error = CaptureScriptError([Modifier, UpdateFunction]()
	{
		Modifier->ProcessEvent(UpdateFunction, nullptr);
	});
	TestTrue(TEXT("No script error"), Error.IsEmpty());
	const FBox Bounds = Modifier->GetNavigationBounds();
	TestTrue(TEXT("Bounds cover the added point"), Bounds.IsValid && Bounds.IsInside(FVector(1500.0, 0.0, 0.0)));

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationTypeExposure_ApplyChangesRecreatesNavSystem,
	"System.Navigation.Scripting.Types.ApplyChangesRecreatesNavigationSystem",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationTypeExposure_ApplyChangesRecreatesNavSystem::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return Environment.bSkipped;
	}

	ANavSystemConfigOverride* Override = Environment.World->SpawnActor<ANavSystemConfigOverride>();
	if (!TestNotNull(TEXT("Override spawned"), Override))
	{
		return false;
	}

	// a config of our own: the assertions below check the pointer changed and that world settings carry this config
	UNavigationSystemModuleConfig* Config = NewObject<UNavigationSystemModuleConfig>(Override);
	Config->DefaultAgentName = TEXT("Default");
	const FObjectProperty* ConfigProperty = CastField<FObjectProperty>(
		ANavSystemConfigOverride::StaticClass()->FindPropertyByName(TEXT("NavigationSystemConfig")));
	if (!TestNotNull(TEXT("NavigationSystemConfig property exists"), ConfigProperty))
	{
		return false;
	}
	ConfigProperty->SetObjectPropertyValue_InContainer(Override, Config);

	UNavigationSystemV1* const PreviousNavSys = Environment.NavSys;
	const FString Error = CaptureScriptError([Override]()
	{
		Override->ApplyChanges();
	});
	TestTrue(TEXT("No script error"), Error.IsEmpty());

	UNavigationSystemV1* const NewNavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(Environment.World);
	TestNotNull(TEXT("World has a navigation system after ApplyChanges"), NewNavSys);
	TestNotEqual(TEXT("Navigation system was recreated"), NewNavSys, PreviousNavSys);
	TestEqual(TEXT("World settings carry the override's config")
		, Environment.World->GetWorldSettings()->GetNavigationSystemConfigOverride(), static_cast<const UNavigationSystemConfig*>(Config));

	return !HasAnyErrors();
}

#endif // WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR
