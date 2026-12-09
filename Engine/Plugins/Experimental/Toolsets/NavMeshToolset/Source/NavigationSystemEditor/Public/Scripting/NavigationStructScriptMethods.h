// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AI/Navigation/NavAgentSelector.h"
#include "NavFilters/NavigationQueryFilter.h"
#include "UObject/Object.h"

#include "NavigationStructScriptMethods.generated.h"

/**
 * Script methods for the navigation bitmask structs FNavAgentSelector and FNavigationFilterFlags.
 *
 * Reflection can't put methods on a struct, so these static functions are hoisted onto the structs for script
 * (ScriptMethod) and called on the struct instance. Methods that
 * change a struct also notify the object that owns it (ScriptMethodNotifyOwner) when the struct was obtained by
 * reference from that object, so the owner is marked dirty and recorded for undo as if the property had been edited;
 * a copy, a literal or a container element has no owner and has to be written back to the owning property.
 * A failed check raises a script error and leaves the struct unchanged.
 *
 * The fields of the navigation settings structs (NavAgentSelector, NavigationFilterFlags, NavMeshResolutionParam,
 * NavLinkGenerationJumpConfig, NavigationFilterArea) are editor-only properties: Python has no attribute or constructor
 * keyword for them, and reads and writes them with get_editor_property and set_editor_property under the snake_case name,
 * for example supports_agent0, nav_flag3, cell_size, jump_length or travel_cost_override.
 */
UCLASS(MinimalAPI)
class UNavigationStructScriptMethods : public UObject
{
	GENERATED_BODY()

public:
	/**
	 * Names of the agents whose bit is set in Selector, in Project Settings > Navigation System > Supported Agents order;
	 * a project with no agents configured reports the fallback agent. Bits beyond the project's agent count are ignored.
	 */
	UFUNCTION(meta = (PythonCallable, ScriptMethod = "GetSelectedAgentNames"))
	static NAVIGATIONSYSTEMEDITOR_API TArray<FName> GetNavAgentSelectorSelectedAgentNames(const FNavAgentSelector& Selector);

	/**
	 * Sets or clears the bit of the agent named AgentName (the first one, when the project repeats a name)
	 * and marks the selector initialized, so a NavArea does not overwrite it from its legacy per-agent flags.
	 * Raises when AgentName is None or not one of the project's supported agents.
	 */
	UFUNCTION(meta = (PythonCallable, ScriptMethod = "SetAgentSelected", ScriptMethodMutable, ScriptMethodNotifyOwner))
	static NAVIGATIONSYSTEMEDITOR_API void SetNavAgentSelectorAgentSelected(UPARAM(ref) FNavAgentSelector& Selector, FName AgentName, bool bSelected);

	/**
	 * Sets every agent bit (true: the editor's "all agents" state) or clears all of them (false),
	 * and marks the selector initialized.
	 */
	UFUNCTION(meta = (PythonCallable, ScriptMethod = "SetAllAgentsSelected", ScriptMethodMutable, ScriptMethodNotifyOwner))
	static NAVIGATIONSYSTEMEDITOR_API void SetNavAgentSelectorAllAgents(UPARAM(ref) FNavAgentSelector& Selector, bool bSelected);

	/**
	 * Zero-based indices (0-15) of the flags set in Flags. Flags have no runtime names; a project's names are editor
	 * DisplayName metadata set by UNavigationSystemV1::DescribeFilterFlags.
	 */
	UFUNCTION(meta = (PythonCallable, ScriptMethod = "GetSetFlagIndices"))
	static NAVIGATIONSYSTEMEDITOR_API TArray<int32> GetNavigationFilterFlagIndices(const FNavigationFilterFlags& Flags);

	/** Sets or clears flag FlagIndex (0-15). Raises when FlagIndex is outside that range. */
	UFUNCTION(meta = (PythonCallable, ScriptMethod = "SetFlag", ScriptMethodMutable, ScriptMethodNotifyOwner))
	static NAVIGATIONSYSTEMEDITOR_API void SetNavigationFilterFlag(UPARAM(ref) FNavigationFilterFlags& Flags, int32 FlagIndex, bool bSet);
};
