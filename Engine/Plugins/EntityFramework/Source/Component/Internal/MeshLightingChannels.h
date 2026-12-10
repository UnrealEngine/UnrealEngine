// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Engine/EngineTypes.h"

namespace UE::SceneGraph::MeshVisualization
{

/** The lighting channels from mesh_component's AffectedByLightingChannel0 / 1 / 2, packed the same way for every source of BuildMassVisualization. */
inline FLightingChannels MakeLightingChannels(bool bInChannel0, bool bInChannel1, bool bInChannel2)
{
	FLightingChannels LightingChannels;
	LightingChannels.bChannel0 = bInChannel0;
	LightingChannels.bChannel1 = bInChannel1;
	LightingChannels.bChannel2 = bInChannel2;
	return LightingChannels;
}

} // namespace UE::SceneGraph::MeshVisualization
