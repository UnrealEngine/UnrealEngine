// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AgentGroup.agent_group_interface.gen.h"
#include "AgentGroup.find_owning_teams_event.gen.h"
#include "AgentGroup.owning_team_changed_event.gen.h"
#include "AgentGroup.team_ownership_component.gen.h"
#include "Component.h"
#include "UObject/Object.h"

namespace verse
{
	/** Logic is in team_ownership_component.native.verse. This binds OwningTeams so that C++ can read the teams the event found. */
	class find_owning_teams_event : public UObject
	{
		FIND_OWNING_TEAMS_EVENT_DEF();

	public:

		/**
		 * Returned teams are in Verse VM storage.
		 * The reference is only valid until the event is next replied to. Copy the array to keep it longer.
		 */
		[[nodiscard]] const TArray<TInterfaceInstance<agent_group_interface>>& GetOwningTeamsRef() const
		{
			return OwningTeams.Get();
		}

	private:

		/** Declared in team_ownership_component.native.verse and bound here. */
		TPtr<TArray<TInterfaceInstance<agent_group_interface>>> OwningTeams;
	};

	/** Declared in team_ownership_component.native.verse. Native so that team_ownership_component can send it from C++. */
	class owning_team_changed_event : public UObject
	{
		OWNING_TEAM_CHANGED_EVENT_DEF();
	};

	/**
	 * Logic is in team_ownership_component.native.verse. This binds Teams so that C++ can read them in place, and sends
	 * owning_team_changed_event, which Verse cannot do from a <transacts> function or when entering or leaving the scene.
	 */
	class team_ownership_component : public component
	{
		TEAM_OWNERSHIP_COMPONENT_DEF();

	public:

		/**
		 * Returned teams are in Verse VM storage.
		 * The reference is only valid until the next ownership mutation. Copy the array to keep it longer.
		 */
		[[nodiscard]] const TArray<TInterfaceInstance<agent_group_interface>>& GetTeamsRef() const
		{
			return Teams.Get();
		}

	protected:

		// ~Begin component interface.
		AGENTGROUP_API virtual void OnAddedToSceneInternal() override;
		AGENTGROUP_API virtual void OnRemovingFromSceneInternal() override;
		// ~End component interface.

	private:

		/** Declared in team_ownership_component.native.verse and bound here. */
		TPtr<TArray<TInterfaceInstance<agent_group_interface>>> Teams;

		/**
		 * Sends SceneEvent down from this component's entity when the calling transaction commits, for Verse AddTeam() and RemoveTeam(). Ignores whether it was consumed.
		 * Exported because VNI emits its dispatch thunk into every module that references team_ownership_component.
		 */
		AGENTGROUP_API void SendDownInternal(const TInterfaceInstance<scene_event> SceneEvent);

		/** Whether this component entering or leaving the scene changes the owners of anything below it. */
		[[nodiscard]] bool DoesSceneChangeAffectOwners() const;
	};
}
