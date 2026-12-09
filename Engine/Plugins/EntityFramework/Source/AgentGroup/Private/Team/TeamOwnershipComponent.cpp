// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Team/TeamOwnershipComponent.h"

#include "AgentGroup.find_owning_teams_event.gen.ipp"
#include "AgentGroup.h"
#include "AgentGroup.owning_team_changed_event.gen.ipp"
#include "AgentGroup.team_ownership_component.gen.ipp"
#include "Entity.h"
#include "EntityTypes.h"
#include "VerseStm.h"

using namespace verse;

FIND_OWNING_TEAMS_EVENT_IMPL()
OWNING_TEAM_CHANGED_EVENT_IMPL()
TEAM_OWNERSHIP_COMPONENT_IMPL()

void team_ownership_component::OnAddedToSceneInternal()
{
	Super::OnAddedToSceneInternal();

	entity* const OwningEntity = GetEntity();
	if (OwningEntity && DoesSceneChangeAffectOwners())
	{
		SendDownInternal(NewObject<owning_team_changed_event>(OwningEntity, NAME_None, RF_Transactional));
	}
}

void team_ownership_component::OnRemovingFromSceneInternal()
{
	entity* const OwningEntity = GetEntity();
	if (OwningEntity && DoesSceneChangeAffectOwners())
	{
		// Delay the send so any receivers who reply with a find_owning_teams_event will not be given teams from this component.
		// Once EntityFramework exposes whether a component is being removed from the scene, remove the delay here and have OnReceive not reply when the removal is happening.
		OwningEntity->RunOrPendOperation([](const TNotNull<entity*> TeamOwnershipEntity, const bool)
		{
			TeamOwnershipEntity->SendDown(NewObject<owning_team_changed_event>(TeamOwnershipEntity, NAME_None, RF_Transactional));
		});
	}

	Super::OnRemovingFromSceneInternal();
}

void team_ownership_component::SendDownInternal(const TInterfaceInstance<scene_event> SceneEvent)
{
	// A component that is not in the scene does not own its entity yet, or no longer does, so there is no change to report.
	entity* const OwningEntity = GetEntity();
	if (!OwningEntity || !IsInScene())
	{
		return;
	}

	// Sent from the entity rather than the component, because component::SendDown only reaches this component's OnReceive.
	::Verse::Stm::OnCommit([OwningEntity, SceneEvent]
	{
		OwningEntity->SendDown(SceneEvent);
	});
}

bool team_ownership_component::DoesSceneChangeAffectOwners() const
{
	// A component with no teams owns nothing.
	if (GetTeamsRef().IsEmpty())
	{
		return false;
	}

#if WITH_EDITOR
	// The internal scene callbacks also run while the scene is being authored in the editor, where Verse receivers should not run.
	if (UE::SceneGraphUtil::IsAuthoringEntityData(this))
	{
		return false;
	}
#endif

	return true;
}
