// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR

#include "Components/SplineComponent.h"
#include "GameFramework/WorldSettings.h"
#include "NavigationEditorTestEnvironment.h"
#include "Scripting/NavigationEditorSubsystem.h"
#include "NavigationScriptingTestUtils.h"
#include "NavigationSystem.h"
#include "NavSystemConfigOverride.h"
#include "SplineNavModifierComponent.h"
#include "UObject/Package.h"

using UE::Navigation::NavMeshTestUtils::FNavMeshTestEnvironment;
using UE::Navigation::ScriptingTestUtils::CaptureScriptError;
using UE::Navigation::ScriptingTestUtils::FScopedBlankWorld;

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
	if (!TestNotNull(TEXT("AttachedSpline property exists"), AttachedSplineProperty))
	{
		return false;
	}
	AttachedSplineProperty->SetValue_InContainer(Modifier, &SplineReference);
	Modifier->RegisterComponent();

	// registration computed bounds for the point above; the point added now is only covered after an explicit update
	Spline->AddSplinePoint(FVector(1600.0, 0.0, 0.0), ESplineCoordinateSpace::World);
	TestFalse(TEXT("Bounds are stale before the update"), Modifier->GetNavigationBounds().IsInside(FVector(1500.0, 0.0, 0.0)));

	const FString Error = CaptureScriptError([Modifier]()
	{
		UNavigationEditorSubsystem::UpdateSplineNavModifier(Modifier);
	});
	TestTrue(TEXT("No script error"), Error.IsEmpty());
	const FBox Bounds = Modifier->GetNavigationBounds();
	TestTrue(TEXT("Bounds cover the added point"), Bounds.IsValid && Bounds.IsInside(FVector(1500.0, 0.0, 0.0)));

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationTypeExposure_UpdateSplineNavModifierWithoutNavigationSystem,
	"System.Navigation.Scripting.Types.UpdateSplineNavModifierWithoutNavigationSystemRecalculatesBounds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationTypeExposure_UpdateSplineNavModifierWithoutNavigationSystem::RunTest(const FString& Parameters)
{
	const FScopedBlankWorld Blank(TEXT("NavigationTypeExposureBlankWorld"));
	AActor* Actor = Blank.World->SpawnActor<AActor>();
	if (!TestNotNull(TEXT("The blank world spawned an actor"), Actor))
	{
		return false;
	}
	USplineComponent* Spline = NewObject<USplineComponent>(Actor, TEXT("Spline"));
	Spline->AddSplinePoint(FVector(800.0, 0.0, 0.0), ESplineCoordinateSpace::World);
	Actor->SetRootComponent(Spline);
	Spline->RegisterComponent();

	USplineNavModifierComponent* Modifier = NewObject<USplineNavModifierComponent>(Actor, TEXT("SplineNavModifier"));
	FComponentReference SplineReference;
	SplineReference.PathToComponent = Spline->GetName();
	const FProperty* AttachedSplineProperty = USplineNavModifierComponent::StaticClass()->FindPropertyByName(TEXT("AttachedSpline"));
	if (!TestNotNull(TEXT("AttachedSpline property exists"), AttachedSplineProperty))
	{
		return false;
	}
	AttachedSplineProperty->SetValue_InContainer(Modifier, &SplineReference);
	Modifier->RegisterComponent();

	Spline->AddSplinePoint(FVector(1600.0, 0.0, 0.0), ESplineCoordinateSpace::World);
	TestFalse(TEXT("Bounds are stale before the update"), Modifier->GetNavigationBounds().IsInside(FVector(1500.0, 0.0, 0.0)));
	const FString Error = CaptureScriptError([Modifier]()
	{
		UNavigationEditorSubsystem::UpdateSplineNavModifier(Modifier);
	});
	TestTrue(TEXT("No navigation system raises nothing"), Error.IsEmpty());
	TestTrue(TEXT("Bounds cover the added point"), Modifier->GetNavigationBounds().IsInside(FVector(1500.0, 0.0, 0.0)));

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
	// the new map is already dirty; clean it so the check sees the wrapper's own mark
	Override->GetPackage()->ClearDirtyFlag();
	const FString Error = CaptureScriptError([Override]()
	{
		UNavigationEditorSubsystem::ApplyNavSystemConfigOverride(Override);
	});
	TestTrue(TEXT("No script error"), Error.IsEmpty());
	TestTrue(TEXT("The override's package is dirty, so the config is saved"), Override->GetPackage()->IsDirty());

	UNavigationSystemV1* const NewNavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(Environment.World);
	TestNotNull(TEXT("World has a navigation system after ApplyChanges"), NewNavSys);
	TestNotEqual(TEXT("Navigation system was recreated"), NewNavSys, PreviousNavSys);
	TestEqual(TEXT("World settings carry the override's config")
		, Environment.World->GetWorldSettings()->GetNavigationSystemConfigOverride(), static_cast<const UNavigationSystemConfig*>(Config));

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationTypeExposure_WrappersRaise,
	"System.Navigation.Scripting.Types.SplineModifierAndOverrideWrappersRaise",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationTypeExposure_WrappersRaise::RunTest(const FString& Parameters)
{
	FString Error = CaptureScriptError([]()
	{
		UNavigationEditorSubsystem::UpdateSplineNavModifier(nullptr);
	});
	TestTrue(TEXT("A null spline modifier raises"), Error.Contains(TEXT("Component must not be null")));

	Error = CaptureScriptError([]()
	{
		UNavigationEditorSubsystem::ApplyNavSystemConfigOverride(nullptr);
	});
	TestTrue(TEXT("A null override raises"), Error.Contains(TEXT("Override must not be null")));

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
	USplineNavModifierComponent* Unregistered = NewObject<USplineNavModifierComponent>(Actor, TEXT("UnregisteredModifier"));
	Error = CaptureScriptError([Unregistered]()
	{
		UNavigationEditorSubsystem::UpdateSplineNavModifier(Unregistered);
	});
	TestTrue(TEXT("An unregistered spline modifier raises"), Error.Contains(TEXT("is not registered in a world")));

	ANavSystemConfigOverride* Override = Environment.World->SpawnActor<ANavSystemConfigOverride>();
	if (!TestNotNull(TEXT("Override spawned"), Override))
	{
		return false;
	}
	const FObjectProperty* ConfigProperty = CastFieldChecked<FObjectProperty>(
		ANavSystemConfigOverride::StaticClass()->FindPropertyByName(TEXT("NavigationSystemConfig")));

	// a config outered elsewhere would not be saved with the map
	UNavigationSystemModuleConfig* TransientConfig = NewObject<UNavigationSystemModuleConfig>(GetTransientPackage());
	ConfigProperty->SetObjectPropertyValue_InContainer(Override, TransientConfig);
	UNavigationSystemV1* const PreviousNavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(Environment.World);
	Error = CaptureScriptError([Override]()
	{
		UNavigationEditorSubsystem::ApplyNavSystemConfigOverride(Override);
	});
	TestTrue(TEXT("A config not outered to the override raises"), Error.Contains(TEXT("must be created with the override as its outer")));
	TestEqual(TEXT("The raise leaves the navigation system in place")
		, FNavigationSystem::GetCurrent<UNavigationSystemV1>(Environment.World), PreviousNavSys);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationTypeExposure_ApplyOverrideWithoutConfig,
	"System.Navigation.Scripting.Types.ApplyOverrideWithoutConfigUsesWorldSettingsConfig",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationTypeExposure_ApplyOverrideWithoutConfig::RunTest(const FString& Parameters)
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
	const FObjectProperty* ConfigProperty = CastFieldChecked<FObjectProperty>(
		ANavSystemConfigOverride::StaticClass()->FindPropertyByName(TEXT("NavigationSystemConfig")));
	ConfigProperty->SetObjectPropertyValue_InContainer(Override, nullptr);

	// as the button does, the world is recreated from its World Settings config
	UNavigationSystemV1* const PreviousNavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(Environment.World);
	const FString Error = CaptureScriptError([Override]()
	{
		UNavigationEditorSubsystem::ApplyNavSystemConfigOverride(Override);
	});
	TestTrue(TEXT("An override without a config raises nothing"), Error.IsEmpty());
	const UNavigationSystemV1* const RecreatedNavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(Environment.World);
	TestNotNull(TEXT("The world has a navigation system"), RecreatedNavSys);
	TestTrue(TEXT("The navigation system was recreated"), RecreatedNavSys != PreviousNavSys);
	TestNull(TEXT("World settings carry no config override"), Environment.World->GetWorldSettings()->GetNavigationSystemConfigOverride());

	return !HasAnyErrors();
}

#endif // WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR
