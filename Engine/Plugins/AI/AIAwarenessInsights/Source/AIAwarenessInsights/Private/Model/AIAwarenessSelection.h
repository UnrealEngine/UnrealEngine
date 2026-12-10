// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

/** The NPC selected in the AI Awareness views, shared so selecting on the map or in the panel selects it in both. */
class FAIAwarenessSelection
{
public:
	/** 0 when nothing is selected. */
	uint64 GetSelectedAgent() const
	{
		return SelectedAgentId;
	}

	void SetSelectedAgent(uint64 AgentId)
	{
		if (SelectedAgentId != AgentId)
		{
			SelectedAgentId = AgentId;
			++ChangeSerial;
		}
	}

	/** Changes whenever the selection changes, so views know to follow it. */
	uint32 GetChangeSerial() const
	{
		return ChangeSerial;
	}

private:
	uint64 SelectedAgentId = 0;
	uint32 ChangeSerial = 0;
};
