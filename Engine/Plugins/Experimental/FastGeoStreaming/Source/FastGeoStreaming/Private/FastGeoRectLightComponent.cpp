// Copyright Epic Games, Inc. All Rights Reserved.

#include "FastGeoRectLightComponent.h"
#include "Components/RectLightComponent.h"
#include "RectLightSceneProxyDesc.h"
#include "SceneInterface.h"
#include "SceneProxies/LegacySceneProxyFactory.h"

const FFastGeoElementType FFastGeoRectLightComponent::Type(&FFastGeoLocalLightComponent::Type);

FFastGeoRectLightComponent::FFastGeoRectLightComponent(int32 InComponentIndex, FFastGeoElementType InType)
	: Super(InComponentIndex, InType)
{
}

#if WITH_EDITOR
void FFastGeoRectLightComponent::InitializeFromComponent(UActorComponent* Component)
{
	Super::InitializeFromComponent(Component);

	URectLightComponent* RectLightComponent = CastChecked<URectLightComponent>(Component);
	SceneProxyDesc = URectLightComponent::BuildSceneProxyDesc(*RectLightComponent);
	SceneProxyDesc.LightComponent = nullptr;
}
#endif

FLightSceneProxy* FFastGeoRectLightComponent::CreateTypedSceneProxy()
{
	check(SceneProxyDesc.SceneInterface == GetScene());
	ILegacySceneProxyFactory* LegacyFactory = SceneProxyDesc.SceneInterface->GetLegacySceneProxyFactory();
	return LegacyFactory ? LegacyFactory->CreateRectLightSceneProxy(SceneProxyDesc) : nullptr;
}