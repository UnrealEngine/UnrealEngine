// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once


#include "SceneGraph.transform_bridge_offset_info.gen.h"

class Actor;

namespace verse
{
	// Sent to a pawn's entity components once the pawn is linked to the entity
	struct transform_bridge_offset_info
	{
		TRANSFORM_BRIDGE_OFFSET_INFO_BODY()

		TWeakObjectPtr<AActor> Actor;
	};
}
