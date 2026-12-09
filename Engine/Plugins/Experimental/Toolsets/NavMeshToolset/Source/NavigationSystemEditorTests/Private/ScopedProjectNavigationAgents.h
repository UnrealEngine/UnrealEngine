// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <initializer_list>

#include "Engine/Engine.h"
#include "Misc/AutomationTest.h"
#include "NavigationScriptingTestNavSystem.h"
#include "Templates/UnrealTemplate.h"

#if WITH_AUTOMATION_TESTS && WITH_EDITOR

namespace UE::Navigation::ScriptingTestUtils
{

// Makes UNavigationScriptingTestNavSystem the project's navigation system class for the scope, with Agents as its
// supported agents. A project without configured Supported Agents (EngineTest) has none on its CDO, so names resolved
// through UNavigationSystemV1::GetProjectSettingsNavigationSystemCDO see only the fallback agent without this.
struct FScopedProjectNavigationAgents
{
	explicit FScopedProjectNavigationAgents(const TArray<FNavDataConfig>& Agents)
		: ClassGuard(GEngine->NavigationSystemClass, UNavigationScriptingTestNavSystem::StaticClass())
		, SavedAgents(GetDefault<UNavigationScriptingTestNavSystem>()->GetSupportedAgents())
	{
		GetMutableDefault<UNavigationScriptingTestNavSystem>()->SetTestSupportedAgents(Agents);
	}

	explicit FScopedProjectNavigationAgents(std::initializer_list<FName> AgentNames)
		: FScopedProjectNavigationAgents(MakeAgents(AgentNames))
	{
	}

	~FScopedProjectNavigationAgents()
	{
		GetMutableDefault<UNavigationScriptingTestNavSystem>()->SetTestSupportedAgents(SavedAgents);
	}

	static TArray<FNavDataConfig> MakeAgents(std::initializer_list<FName> AgentNames)
	{
		TArray<FNavDataConfig> Agents;
		for (const FName AgentName : AgentNames)
		{
			Agents.Add(FNavDataConfig());
			Agents.Last().Name = AgentName;
		}
		return Agents;
	}

	TGuardValue<TSubclassOf<UNavigationSystemBase>> ClassGuard;
	TArray<FNavDataConfig> SavedAgents;
};

} // namespace UE::Navigation::ScriptingTestUtils

#endif // WITH_AUTOMATION_TESTS && WITH_EDITOR
