// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "StreamingComponent.h"
#include "Entity.h"
#include "UObject/CoreNetTypes.h"
#include "SceneGraph.streaming_component.gen.ipp"
#include "SceneGraph.entity_streaming_policy.gen.ipp"
#include "SceneGraph.children_streaming_policy.gen.ipp"

namespace verse
{
	STREAMING_COMPONENT_IMPL()

	ELifetimeCondition streaming_component::GetReplicationCondition() const
	{
		return COND_Never;
	}
}