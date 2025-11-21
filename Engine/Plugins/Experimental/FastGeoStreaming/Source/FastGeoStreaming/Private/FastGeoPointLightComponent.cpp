// Copyright Epic Games, Inc. All Rights Reserved.

#include "FastGeoPointLightComponent.h"
#include "Components/PointLightComponent.h"
#include "PointLightSceneProxy.h"
#include "PointLightSceneProxyDesc.h"
#include "RenderUtils.h"
#include "SceneInterface.h"

const FFastGeoElementType FFastGeoPointLightComponentBase::Type(&FFastGeoLocalLightComponent::Type);

FFastGeoPointLightComponentBase::FFastGeoPointLightComponentBase(int32 InComponentIndex, FFastGeoElementType InType)
	: Super(InComponentIndex, InType)
{
}

FLightSceneProxy* FFastGeoPointLightComponentBase::CreateSceneProxy()
{
	if (ShouldComponentAddToScene() && IsPointLightSupported())
	{
		return CreateTypedSceneProxy();
	}
	return nullptr;
}

bool FFastGeoPointLightComponentBase::IsPointLightSupported() const
{
	const FPointLightSceneProxyDesc& SceneProxyDesc = GetPointLightSceneProxyDesc();
	if (GMaxRHIFeatureLevel <= ERHIFeatureLevel::ES3_1 && SceneProxyDesc.bMovable)
	{
		if (!IsMobileDeferredShadingEnabled(GMaxRHIShaderPlatform))
		{
			// if project does not support dynamic point lights on mobile do not add them to the renderer 
			return MobileForwardEnableLocalLights(GMaxRHIShaderPlatform);
		}
	}
	return true;
}

const FFastGeoElementType FFastGeoPointLightComponent::Type(&FFastGeoPointLightComponentBase::Type);

FFastGeoPointLightComponent::FFastGeoPointLightComponent(int32 InComponentIndex, FFastGeoElementType InType)
	: Super(InComponentIndex, InType)
{
}

#if WITH_EDITOR
void FFastGeoPointLightComponent::InitializeFromComponent(UActorComponent* Component)
{
	Super::InitializeFromComponent(Component);

	UPointLightComponent* PointLightComponent = CastChecked<UPointLightComponent>(Component);
	SceneProxyDesc = UPointLightComponent::BuildSceneProxyDesc(*PointLightComponent);
	SceneProxyDesc.LightComponent = nullptr;
}
#endif

FLightSceneProxy* FFastGeoPointLightComponent::CreateTypedSceneProxy()
{
	FSceneInterface* Scene = GetScene();
	check(Scene);
	SceneProxyDesc.SceneInterface = Scene;
	return new FPointLightSceneProxy(SceneProxyDesc);
}