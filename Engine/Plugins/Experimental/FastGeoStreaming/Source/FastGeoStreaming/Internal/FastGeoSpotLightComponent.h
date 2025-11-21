// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "FastGeoPointLightComponent.h"
#include "SpotLightSceneProxyDesc.h"

class FASTGEOSTREAMING_API FFastGeoSpotLightComponent : public FFastGeoPointLightComponentBase
{
public:
	typedef FFastGeoPointLightComponentBase Super;

	/** Static type identifier for this element class */
	static const FFastGeoElementType Type;

	FFastGeoSpotLightComponent(int32 InComponentIndex = INDEX_NONE, FFastGeoElementType InType = Type);
	virtual ~FFastGeoSpotLightComponent() = default;

	//~ Begin FFastGeoComponent interface
#if WITH_EDITOR
	virtual void InitializeFromComponent(UActorComponent* Component) override;
#endif
	//~ End FFastGeoComponent interface

protected:
	//~ Begin FFastGeoPointLightComponentBase interface
	virtual FPointLightSceneProxyDesc& GetPointLightSceneProxyDesc() override { return SceneProxyDesc; }
	virtual const FPointLightSceneProxyDesc& GetPointLightSceneProxyDesc() const override { return SceneProxyDesc; }
	virtual FLightSceneProxy* CreateTypedSceneProxy() override;
	//~ End FFastGeoPointLightComponentBase interface

private:
	FSpotLightSceneProxyDesc SceneProxyDesc{};
};
