// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_EDITOR

#include "NavigationScriptingTestUtils.h"

using UE::Navigation::ScriptingTestUtils::EPythonTestOutcome;
using UE::Navigation::ScriptingTestUtils::RunPython;

//----------------------------------------------------------------------//
// The navigation settings structs in Python
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationSettingsStructExposure_Python,
	"System.Navigation.Scripting.Types.SettingsStructsReachPython",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationSettingsStructExposure_Python::RunTest(const FString& Parameters)
{
	// the structs reach Python through the exported properties that hold them; EditAnywhere-only fields get no constructor keyword
	// and are reached by name through the editor property path. Without Python the test has nothing left to check, which the warning says
	const EPythonTestOutcome Outcome = RunPython(*this, TEXT(
		"for type_name in ('NavMeshResolutionParam', 'NavLinkGenerationJumpConfig', 'NavigationFilterArea', "
		"'NavAgentSelector', 'NavigationFilterFlags'):\n"
		"    getattr(unreal, type_name)()\n"
		"try:\n"
		"    unreal.NavMeshResolutionParam(cell_size=20)\n"
		"except TypeError:\n"
		"    pass\n"
		"else:\n"
		"    raise AssertionError('cell_size is not a constructor keyword')\n"
		"param = unreal.NavMeshResolutionParam()\n"
		"param.set_editor_property('cell_size', 20.0)\n"
		"assert param.get_editor_property('cell_size') == 20.0\n"
		"selector = unreal.NavAgentSelector()\n"
		"assert selector.get_editor_property('supports_agent1') is True, 'a default selector has agent 1 set'\n"
		"selector.set_editor_property('supports_agent1', False)\n"
		"assert selector.get_editor_property('supports_agent1') is False\n"
		"selector.set_editor_property('supports_agent1', True)\n"
		"assert selector.get_editor_property('supports_agent1') is True\n"
		"flags = unreal.NavigationFilterFlags()\n"
		"flags.set_editor_property('nav_flag3', True)\n"
		"assert flags.get_editor_property('nav_flag3') is True\n"
		"area = unreal.NavigationFilterArea()\n"
		"area.set_editor_property('override_travel_cost', True)\n"
		"area.set_editor_property('travel_cost_override', 2.5)\n"
		"assert area.get_editor_property('travel_cost_override') == 2.5\n"
		"jump = unreal.NavLinkGenerationJumpConfig()\n"
		"jump.set_editor_property('jump_length', 300.0)\n"
		"assert jump.get_editor_property('jump_length') == 300.0\n"));
	if (Outcome == EPythonTestOutcome::Skipped)
	{
		AddWarning(TEXT("Python did not run, so the settings structs' Python surface was not exercised"));
	}

	return !HasAnyErrors();
}

#endif // WITH_AUTOMATION_TESTS && WITH_EDITOR
