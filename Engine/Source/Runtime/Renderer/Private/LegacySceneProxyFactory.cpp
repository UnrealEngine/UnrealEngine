// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LegacySceneProxyFactory.h"
#include "Components/DirectionalLightSceneProxy.h"
#include "PointLightSceneProxy.h"
#include "RectLightSceneProxy.h"
#include "SpotLightSceneProxy.h"

FLightSceneProxy* FLegacySceneProxyFactory::CreatePointLightSceneProxy(const FPointLightSceneProxyDesc& Desc)
{
	return new FPointLightSceneProxy(Desc);
}

FLightSceneProxy* FLegacySceneProxyFactory::CreateSpotLightSceneProxy(const FSpotLightSceneProxyDesc& Desc)
{
	return new FSpotLightSceneProxy(Desc);
}

FLightSceneProxy* FLegacySceneProxyFactory::CreateRectLightSceneProxy(const FRectLightSceneProxyDesc& Desc)
{
	return new FRectLightSceneProxy(Desc);
}

FLightSceneProxy* FLegacySceneProxyFactory::CreateDirectionalLightSceneProxy(const UDirectionalLightComponent& Component)
{
	return new FDirectionalLightSceneProxy(&Component);
}
