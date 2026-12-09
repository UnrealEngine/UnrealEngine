// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR

#include "AI/NavigationSystemConfig.h"
#include "GameFramework/WorldSettings.h"
#include "NavigationEditorTestEnvironment.h"
#include "NavigationScriptingTestUtils.h"
#include "NavigationSystem.h"
#include "NavSystemConfigOverride.h"
#include "UObject/PropertyAccessUtil.h"
#include "UObject/UnrealType.h"

using UE::Navigation::NavMeshTestUtils::FNavMeshTestEnvironment;
using UE::Navigation::ScriptingTestUtils::EPythonTestOutcome;
using UE::Navigation::ScriptingTestUtils::RunPython;

//----------------------------------------------------------------------//
// PythonType on the navigation system config class, inherited by the module config
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationSystemConfigExposure_PythonType,
	"System.Navigation.Scripting.Types.NavigationSystemConfigIsPythonType",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationSystemConfigExposure_PythonType::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("UNavigationSystemConfig is PythonType"), UNavigationSystemConfig::StaticClass()->HasMetaData(TEXT("PythonType")));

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

	// a new config object assigned through the editor property access gate, without the change notification that would
	// re-register the override and replace the environment's navigation system
	UNavigationSystemModuleConfig* Config = NewObject<UNavigationSystemModuleConfig>(Override);
	const FObjectProperty* ConfigProperty = CastFieldChecked<FObjectProperty>(
		ANavSystemConfigOverride::StaticClass()->FindPropertyByName(TEXT("NavigationSystemConfig")));
	const EPropertyAccessResultFlags Result = PropertyAccessUtil::SetPropertyValue_Object(ConfigProperty, Override, ConfigProperty, &Config
		, INDEX_NONE, PropertyAccessUtil::EditorReadOnlyFlags, EPropertyAccessChangeNotifyMode::Never);
	TestTrue(TEXT("Config assigned through the editor property path"), Result == EPropertyAccessResultFlags::Success);
	TestEqual(TEXT("Config is set"), ConfigProperty->GetObjectPropertyValue_InContainer(Override), static_cast<UObject*>(Config));

	// the script builds its own config, assigns it and applies it; the C++ one above only proves the editor property path
	const EPythonTestOutcome Outcome = RunPython(*this, FString::Printf(TEXT(
		"override = unreal.find_object(None, '%s')\n"
		"assert override is not None\n"
		"config = unreal.new_object(unreal.NavigationSystemModuleConfig, outer=override)\n"
		"config.set_editor_property('default_agent_name', 'Default')\n"
		"assert config.get_editor_property('default_agent_name') == 'Default'\n"
		"mask = config.get_editor_property('supported_agents_mask')\n"
		"assert isinstance(mask, unreal.NavAgentSelector)\n"
		"override.set_editor_property('navigation_system_config', config, notify_mode=unreal.PropertyAccessChangeNotifyMode.NEVER)\n"
		"assert override.get_editor_property('navigation_system_config') == config\n"
		"unreal.NavigationEditorSubsystem.apply_nav_system_config_override(override)\n"), *Override->GetPathName()));
	if (Outcome == EPythonTestOutcome::Skipped)
	{
		AddWarning(TEXT("Python did not run, so the config was not built or applied from script"));
		return !HasAnyErrors();
	}

	const UNavigationSystemConfig* Applied = Environment.World->GetWorldSettings()->GetNavigationSystemConfigOverride();
	if (TestNotNull(TEXT("World settings carry a config override"), Applied))
	{
		TestTrue(TEXT("The applied config is the script's, not the C++ one"), Applied != Config);
		TestTrue(TEXT("The applied config is a module config"), Applied->IsA<UNavigationSystemModuleConfig>());
		TestEqual(TEXT("The applied config is outered to the override"), Applied->GetOuter(), static_cast<UObject*>(Override));
	}
	const UNavigationSystemV1* AppliedNavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(Environment.World);
	TestNotNull(TEXT("The world has a navigation system after the apply"), AppliedNavSys);
	TestTrue(TEXT("The apply recreated the navigation system"), AppliedNavSys != Environment.NavSys);

	return !HasAnyErrors();
}

#endif // WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR
