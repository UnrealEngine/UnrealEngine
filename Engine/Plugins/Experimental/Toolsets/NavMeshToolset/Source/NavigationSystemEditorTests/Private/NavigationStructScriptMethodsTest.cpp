// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR

#include "Engine/Engine.h"
#include "NavMesh/NavMeshBoundsVolume.h"
#include "NavigationEditorTestEnvironment.h"
#include "EngineUtils.h"
#include "NavigationScriptingTestUtils.h"
#include "ScopedProjectNavigationAgents.h"
#include "NavigationSystem.h"
#include "Scripting/NavigationStructScriptMethods.h"

using UE::Navigation::NavMeshTestUtils::FNavMeshTestEnvironment;
using UE::Navigation::ScriptingTestUtils::FScopedProjectNavigationAgents;
using UE::Navigation::ScriptingTestUtils::EPythonTestOutcome;
using UE::Navigation::ScriptingTestUtils::RunPython;
using UE::Navigation::ScriptingTestUtils::CaptureScriptError;
using UE::Navigation::ScriptingTestUtils::FindVolumeBounds;
using UE::Navigation::ScriptingTestUtils::TickDeltaSeconds;

//----------------------------------------------------------------------//
// FNavAgentSelector methods
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationStructScriptMethods_AgentSelector,
	"System.Navigation.Scripting.Types.NavAgentSelectorMethods",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationStructScriptMethods_AgentSelector::RunTest(const FString& Parameters)
{
	const FName FirstAgent = TEXT("Default");
	const FScopedProjectNavigationAgents ProjectAgents({ FirstAgent, FName(TEXT("Large")) });

	FNavAgentSelector Selector;
	Selector.MarkInitialized();
	TestTrue(TEXT("A default selector selects every project agent")
		, UNavigationStructScriptMethods::GetNavAgentSelectorSelectedAgentNames(Selector) == TArray<FName>({ FirstAgent, TEXT("Large") }));

	UNavigationStructScriptMethods::SetNavAgentSelectorAllAgents(Selector, false);
	TestEqual(TEXT("Cleared selector selects nothing"), UNavigationStructScriptMethods::GetNavAgentSelectorSelectedAgentNames(Selector).Num(), 0);
	TestTrue(TEXT("Clearing all keeps the initialized marker"), Selector.IsInitialized());

	FString Error = CaptureScriptError([&Selector, FirstAgent]()
	{
		UNavigationStructScriptMethods::SetNavAgentSelectorAgentSelected(Selector, FirstAgent, true);
	});
	TestTrue(TEXT("Selecting a known agent raises nothing"), Error.IsEmpty());
	TestTrue(TEXT("Selected agent is reported by name")
		, UNavigationStructScriptMethods::GetNavAgentSelectorSelectedAgentNames(Selector) == TArray<FName>{ FirstAgent });
	TestTrue(TEXT("Selecting an agent keeps the initialized marker"), Selector.IsInitialized());

	UNavigationStructScriptMethods::SetNavAgentSelectorAgentSelected(Selector, FirstAgent, false);
	TestEqual(TEXT("Deselecting the agent clears its bit"), UNavigationStructScriptMethods::GetNavAgentSelectorSelectedAgentNames(Selector).Num(), 0);

	UNavigationStructScriptMethods::SetNavAgentSelectorAllAgents(Selector, true);
	TestEqual(TEXT("Selecting all sets every agent bit"), Selector.GetAgentBits(), static_cast<uint32>(FNavAgentSelector::AllAgentsMask));
	TestTrue(TEXT("Selecting all keeps the initialized marker"), Selector.IsInitialized());

	// a selector built from script starts without the marker; a NavArea would overwrite it from its legacy flags
	FNavAgentSelector FreshForAll;
	UNavigationStructScriptMethods::SetNavAgentSelectorAllAgents(FreshForAll, false);
	TestTrue(TEXT("Setting all agents marks a fresh selector initialized"), FreshForAll.IsInitialized());
	FNavAgentSelector FreshForOne;
	UNavigationStructScriptMethods::SetNavAgentSelectorAgentSelected(FreshForOne, FirstAgent, false);
	TestTrue(TEXT("Setting one agent marks a fresh selector initialized"), FreshForOne.IsInitialized());

	// raise paths: unknown name and NAME_None leave the selector unchanged
	const uint32 BitsBefore = Selector.PackedBits;
	Error = CaptureScriptError([&Selector]()
	{
		UNavigationStructScriptMethods::SetNavAgentSelectorAgentSelected(Selector, TEXT("NoSuchAgent"), true);
	});
	TestTrue(TEXT("Unknown agent raises and names the known agents"), Error.Contains(TEXT("NoSuchAgent")) && Error.Contains(FirstAgent.ToString()));
	Error = CaptureScriptError([&Selector]()
	{
		UNavigationStructScriptMethods::SetNavAgentSelectorAgentSelected(Selector, NAME_None, true);
	});
	TestTrue(TEXT("NAME_None raises"), Error.Contains(TEXT("not one of the project's supported agents")));
	TestEqual(TEXT("A raised call leaves the selector unchanged"), Selector.PackedBits, BitsBefore);

	return !HasAnyErrors();
}

//----------------------------------------------------------------------//
// Agent names resolve through the project settings CDO of GEngine->NavigationSystemClass
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationStructScriptMethods_AgentNamesFromProjectClass,
	"System.Navigation.Scripting.Types.NavAgentSelectorResolvesProjectNavigationSystemClass",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationStructScriptMethods_AgentNamesFromProjectClass::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("GEngine"), GEngine))
	{
		return false;
	}

	FNavAgentSelector Selector;
	UNavigationStructScriptMethods::SetNavAgentSelectorAllAgents(Selector, false);
	{
		const FScopedProjectNavigationAgents ProjectAgents({ FName(TEXT("DerivedOnlyAgent")) });
		const FString Error = CaptureScriptError([&Selector]()
		{
			UNavigationStructScriptMethods::SetNavAgentSelectorAgentSelected(Selector, TEXT("DerivedOnlyAgent"), true);
		});
		TestTrue(TEXT("Agent of the registered class resolves"), Error.IsEmpty());
		TestTrue(TEXT("Agent of the registered class is reported")
			, UNavigationStructScriptMethods::GetNavAgentSelectorSelectedAgentNames(Selector) == TArray<FName>{ TEXT("DerivedOnlyAgent") });
	}

	// outside the scope the project's own class answers, and it does not know the agent
	TestFalse(TEXT("Agent of the unregistered class is not reported")
		, UNavigationStructScriptMethods::GetNavAgentSelectorSelectedAgentNames(Selector).Contains(TEXT("DerivedOnlyAgent")));

	// a project with no configured agents runs on the fallback agent, which resolves by its name
	{
		const TArray<FNavDataConfig> EmptyAgents;
		const FScopedProjectNavigationAgents NoAgents(EmptyAgents);
		FNavAgentSelector Fallback;
		UNavigationStructScriptMethods::SetNavAgentSelectorAllAgents(Fallback, false);
		const FString Error = CaptureScriptError([&Fallback]()
		{
			UNavigationStructScriptMethods::SetNavAgentSelectorAgentSelected(Fallback, FNavDataConfig().Name, true);
		});
		TestTrue(TEXT("The fallback agent resolves with no agents configured"), Error.IsEmpty());
		TestTrue(TEXT("The fallback agent is reported with no agents configured")
			, UNavigationStructScriptMethods::GetNavAgentSelectorSelectedAgentNames(Fallback) == TArray<FName>{ FNavDataConfig().Name });
	}

	return !HasAnyErrors();
}

//----------------------------------------------------------------------//
// FNavigationFilterFlags methods
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationStructScriptMethods_FilterFlags,
	"System.Navigation.Scripting.Types.NavigationFilterFlagsMethods",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationStructScriptMethods_FilterFlags::RunTest(const FString& Parameters)
{
	FNavigationFilterFlags Flags;
	TestEqual(TEXT("No flag is set by default"), UNavigationStructScriptMethods::GetNavigationFilterFlagIndices(Flags).Num(), 0);

	FString Error = CaptureScriptError([&Flags]()
	{
		UNavigationStructScriptMethods::SetNavigationFilterFlag(Flags, 0, true);
		UNavigationStructScriptMethods::SetNavigationFilterFlag(Flags, 15, true);
	});
	TestTrue(TEXT("Valid indices raise nothing"), Error.IsEmpty());
	TestTrue(TEXT("Set flags are reported in index order")
		, UNavigationStructScriptMethods::GetNavigationFilterFlagIndices(Flags) == TArray<int32>{ 0, 15 });
	TestTrue(TEXT("Flag bits land in the named fields"), Flags.bNavFlag0 && Flags.bNavFlag15 && !Flags.bNavFlag7);

	UNavigationStructScriptMethods::SetNavigationFilterFlag(Flags, 0, false);
	TestTrue(TEXT("Clearing a flag removes it"), UNavigationStructScriptMethods::GetNavigationFilterFlagIndices(Flags) == TArray<int32>{ 15 });

	const uint16 PackedBefore = Flags.Packed;
	Error = CaptureScriptError([&Flags]()
	{
		UNavigationStructScriptMethods::SetNavigationFilterFlag(Flags, -1, true);
	});
	TestTrue(TEXT("Index -1 raises"), Error.Contains(TEXT("outside 0-15")));
	Error = CaptureScriptError([&Flags]()
	{
		UNavigationStructScriptMethods::SetNavigationFilterFlag(Flags, 16, true);
	});
	TestTrue(TEXT("Index 16 raises"), Error.Contains(TEXT("outside 0-15")));
	TestEqual(TEXT("A raised call leaves the flags unchanged"), Flags.Packed, PackedBefore);

	return !HasAnyErrors();
}

//----------------------------------------------------------------------//
// Python hoisting and owner notification
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationStructScriptMethods_Python,
	"System.Navigation.Scripting.Types.NavAgentSelectorMethodsFromPython",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationStructScriptMethods_Python::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return Environment.bSkipped;
	}
	// registered after Setup so the environment's navigation system is the project's own class
	const FScopedProjectNavigationAgents ProjectAgents({ FName(TEXT("Default")), FName(TEXT("Large")) });

	RunPython(*this, FString::Printf(TEXT(
		"sel = unreal.NavAgentSelector()\n"
		"sel.set_all_agents_selected(False)\n"
		"assert sel.get_selected_agent_names() == []\n"
		"sel.set_agent_selected('%s', True)\n"
		"assert [str(n) for n in sel.get_selected_agent_names()] == ['%s']\n"
		"assert sel.get_editor_property('supports_agent1') is True\n"
		"try:\n"
		"    sel.set_agent_selected(None, True)\n"
		"except TypeError:\n"
		"    pass\n"
		"else:\n"
		"    raise AssertionError('None is rejected by name conversion')\n"
		"try:\n"
		"    sel.set_agent_selected('', True)\n"
		"except RuntimeError:\n"
		"    pass\n"
		"else:\n"
		"    raise AssertionError('an empty name raises')\n")
		, TEXT("Large"), TEXT("Large")));

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationStructScriptMethods_FilterFlagsPython,
	"System.Navigation.Scripting.Types.NavigationFilterFlagsMethodsFromPython",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationStructScriptMethods_FilterFlagsPython::RunTest(const FString& Parameters)
{
	RunPython(*this, TEXT(
		"flags = unreal.NavigationFilterFlags()\n"
		"flags.set_flag(3, True)\n"
		"assert flags.get_set_flag_indices() == [3]\n"
		"try:\n"
		"    flags.set_flag(16, True)\n"
		"except RuntimeError:\n"
		"    pass\n"
		"else:\n"
		"    raise AssertionError('index 16 raises')\n"));

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationStructScriptMethods_OwnerNotificationPython,
	"System.Navigation.Scripting.Types.NavAgentSelectorWriteNotifiesOwnerFromPython",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationStructScriptMethods_OwnerNotificationPython::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return Environment.bSkipped;
	}
	// registered after Setup so the environment's navigation system is the project's own class
	const FScopedProjectNavigationAgents ProjectAgents({ FName(TEXT("Default")), FName(TEXT("Large")) });

	ANavMeshBoundsVolume* Volume = nullptr;
	if (TActorIterator<ANavMeshBoundsVolume> It(Environment.World); It)
	{
		Volume = *It;
	}
	if (!TestNotNull(TEXT("The environment has a bounds volume"), Volume))
	{
		return false;
	}
	Environment.NavSys->Tick(TickDeltaSeconds);
	const FNavigationBounds* RegisteredBefore = FindVolumeBounds(Environment.NavSys, Volume);
	if (!TestNotNull(TEXT("The volume's bounds are registered"), RegisteredBefore))
	{
		return false;
	}
	TestTrue(TEXT("Registered bounds start with agents selected"), RegisteredBefore->SupportedAgents.ContainsAnyAgent());

	const EPythonTestOutcome Outcome = RunPython(*this, FString::Printf(TEXT(
		"volume = unreal.find_object(None, '%s')\n"
		"assert volume is not None\n"
		"volume.get_editor_property('supported_agents').set_all_agents_selected(False)\n"
		"assert volume.get_editor_property('supported_agents').get_selected_agent_names() == []\n")
		, *Volume->GetPathName()));

	if (Outcome == EPythonTestOutcome::Failed)
	{
		return false;
	}
	if (Outcome == EPythonTestOutcome::Skipped)
	{
		AddInfo(TEXT("owner notification not exercised"));
		return !HasAnyErrors();
	}

	// the owner notification re-registers the bounds through PostEditChangeProperty; the system applies them on tick
	TestTrue(TEXT("The write-back preserved the initialized marker"), Volume->SupportedAgents.IsInitialized());
	TestFalse(TEXT("The write-back cleared the volume's agents"), Volume->SupportedAgents.ContainsAnyAgent());
	Environment.NavSys->Tick(TickDeltaSeconds);
	const FNavigationBounds* RegisteredAfter = FindVolumeBounds(Environment.NavSys, Volume);
	if (TestNotNull(TEXT("The volume's bounds are still registered"), RegisteredAfter))
	{
		TestFalse(TEXT("Registered bounds carry the cleared agent mask"), RegisteredAfter->SupportedAgents.ContainsAnyAgent());
	}

	return !HasAnyErrors();
}

#endif // WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR
