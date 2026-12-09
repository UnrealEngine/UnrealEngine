// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AgentGroup.agent_group_interface.gen.h"
#include "AgentGroup.team_collection.gen.h"
#include "AgentGroup.team_collection_component.gen.h"
#include "Component.h"

namespace verse
{
	/** Logic is in team_collection.native.verse. */
	class team_collection_component : public component
	{
		TEAM_COLLECTION_COMPONENT_DEF();
	};
}