// Copyright Epic Games, Inc. All Rights Reserved.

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
