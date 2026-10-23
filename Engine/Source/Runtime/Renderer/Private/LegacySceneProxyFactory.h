// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SceneProxies/LegacySceneProxyFactory.h"

class FLegacySceneProxyFactory final : public ILegacySceneProxyFactory
{
public:
	virtual FLightSceneProxy* CreatePointLightSceneProxy(const FPointLightSceneProxyDesc& Desc) override;
	virtual FLightSceneProxy* CreateSpotLightSceneProxy(const FSpotLightSceneProxyDesc& Desc) override;
	virtual FLightSceneProxy* CreateRectLightSceneProxy(const FRectLightSceneProxyDesc& Desc) override;
	virtual FLightSceneProxy* CreateDirectionalLightSceneProxy(const UDirectionalLightComponent& Component) override;
};
