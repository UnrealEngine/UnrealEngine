// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "FastGeoComponent.h"
#include "LocalLightSceneProxyDesc.h"

class FLightSceneProxy;

class FASTGEOSTREAMING_API FFastGeoLocalLightComponent : public FFastGeoComponent
{
public:
	typedef FFastGeoComponent Super;

	/** Static type identifier for this element class */
	static const FFastGeoElementType Type;

	FFastGeoLocalLightComponent(int32 InComponentIndex = INDEX_NONE, FFastGeoElementType InType = Type);
	virtual ~FFastGeoLocalLightComponent() = default;

	//~ Begin FFastGeoComponent interface
	virtual void Serialize(FArchive& Ar) override;
	virtual bool ShouldComponentAddToRenderScene() const override;
	virtual void CreateRenderState(FRegisterComponentContext* Context) override;
	virtual void DestroyRenderState(FFastGeoDestroyRenderStateContext* Context) override;
	virtual void UpdateVisibility() override;
#if WITH_EDITOR
	virtual void InitializeFromComponent(UActorComponent* Component) override;
#endif
	//~ End FFastGeoComponent interface

protected:
	virtual FLocalLightSceneProxyDesc& GetLocalLightSceneProxyDesc() = 0;
	virtual const FLocalLightSceneProxyDesc& GetLocalLightSceneProxyDesc() const = 0;
	virtual FLightSceneProxy* CreateTypedSceneProxy() = 0;

	void InitializeSceneProxyDescDynamicProperties();
	bool UpdateVisibilityInternal();

private:
	FLightSceneProxy* CreateSceneProxy();

	// Persistent data
	bool bAffectsWorld = true;
	bool bSourceComponentIsVisible = true;

	// Transient data
	bool bIsVisible = true;
	FLightSceneProxy* SceneProxy = nullptr;
};