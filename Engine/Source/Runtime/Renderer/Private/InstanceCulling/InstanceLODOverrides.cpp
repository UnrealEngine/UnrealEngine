// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InstanceCulling/InstanceLODOverrides.h"

#include "RenderGraphBuilder.h"
#include "SystemTextures.h"

namespace UE::InstanceLODOverrides
{
	void GetDefaultParameters(FInstanceLODOverrideParameters& OutParameters, FRDGBuilder& GraphBuilder)
	{
		OutParameters.InstanceStates = GraphBuilder.CreateSRV(GSystemTextures.GetDefaultByteAddressBuffer(GraphBuilder, 4u));
		OutParameters.NumInstanceStates = 0;
	}
}

IMPLEMENT_SCENE_UB_STRUCT(FInstanceLODOverrideParameters, InstanceLODOverrides, UE::InstanceLODOverrides::GetDefaultParameters);
