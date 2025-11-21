// Copyright Epic Games, Inc. All Rights Reserved.

#include "FastGeoLocalLightComponent.h"
#include "FastGeoWorldSubsystem.h"
#include "Components/LocalLightComponent.h"
#include "PointLightSceneProxy.h"
#include "PointLightSceneProxyDesc.h"
#include "LightComponentId.h"
#include "LightSceneDesc.h"
#include "RenderUtils.h"
#include "SceneInterface.h"

const FFastGeoElementType FFastGeoLocalLightComponent::Type(&FFastGeoComponent::Type);

FFastGeoLocalLightComponent::FFastGeoLocalLightComponent(int32 InComponentIndex, FFastGeoElementType InType)
	: Super(InComponentIndex, InType)
	, bAffectsWorld(true)
	, bSourceComponentIsVisible(true)
	, bIsVisible(true)
	, SceneProxy(nullptr)
{
}

#if WITH_EDITOR
void FFastGeoLocalLightComponent::InitializeFromComponent(UActorComponent* Component)
{
	Super::InitializeFromComponent(Component);

	ULocalLightComponent* LocalLightComponent = CastChecked<ULocalLightComponent>(Component);
	bAffectsWorld = LocalLightComponent->bAffectsWorld;
	bSourceComponentIsVisible = LocalLightComponent->IsVisible() && LocalLightComponent->GetOwner() && !LocalLightComponent->GetOwner()->IsHidden();
}
#endif

void FFastGeoLocalLightComponent::Serialize(FArchive& Ar)
{
	Super::Serialize(Ar);

	// Serialize persistent data
	Ar << bAffectsWorld;
	Ar << bSourceComponentIsVisible;

	// Serialize persistent data from FLocalLightSceneProxyDesc
	FLocalLightSceneProxyDesc& SceneProxyDesc = GetLocalLightSceneProxyDesc();
	SceneProxyDesc.Serialize(Ar);

	if (Ar.IsPersistent() && Ar.IsLoading())
	{
		// Initialize LightComponentId as it's not serialized
		SceneProxyDesc.LightComponentId = FLightComponentId::GetNextId();
	}
}

bool FFastGeoLocalLightComponent::ShouldComponentAddToRenderScene() const
{
	return Super::ShouldComponentAddToRenderScene() && bAffectsWorld && bSourceComponentIsVisible && bIsVisible;
}

void FFastGeoLocalLightComponent::CreateRenderState(FRegisterComponentContext* Context)
{
	InitializeSceneProxyDescDynamicProperties();
	if (!ShouldComponentAddToRenderScene())
	{
		ProxyState = EProxyCreationState::None;
		return;
	}

	FWriteScopeLock WriteLock(*Lock.Get());
	check(ProxyState == EProxyCreationState::None);
	ProxyState = EProxyCreationState::Creating;
	bRenderStateDirty = false;

	check(!SceneProxy);
	SceneProxy = CreateSceneProxy();
	if (SceneProxy)
	{
		check(bIsVisible);
		FLightSceneDesc LightSceneDesc{ .Transform = WorldTransform, .SceneProxy = SceneProxy};
		FSceneInterface* Scene = GetScene();
		check(Scene);

		Scene->BatchAddLights(MakeArrayView(&LightSceneDesc, 1));

		check(LightSceneDesc.SceneProxy);
		ProxyState = EProxyCreationState::Created;
	}
	else
	{
		ProxyState = EProxyCreationState::None;
	}
}

FLightSceneProxy* FFastGeoLocalLightComponent::CreateSceneProxy()
{
	check(ShouldComponentAddToRenderScene());

	FSceneInterface* Scene = GetScene();
	check(Scene);
	FLocalLightSceneProxyDesc& SceneProxyDesc = GetLocalLightSceneProxyDesc();
	SceneProxyDesc.SceneInterface = Scene;
	return CreateTypedSceneProxy();
}

void FFastGeoLocalLightComponent::DestroyRenderState(FFastGeoDestroyRenderStateContext* Context)
{
	FWriteScopeLock WriteLock(*Lock.Get());
	check(SceneProxy || ProxyState == EProxyCreationState::None);
	if (SceneProxy)
	{
		check(ProxyState == EProxyCreationState::Created);
		FLightSceneDesc LightSceneDesc{ .Transform = WorldTransform, .SceneProxy = SceneProxy };
		FSceneInterface* Scene = GetScene();
		check(Scene);
		Scene->BatchRemoveLights(MakeArrayView(&LightSceneDesc, 1));
		SceneProxy = nullptr;
		ProxyState = EProxyCreationState::None;
		bRenderStateDirty = false;
	}
}

void FFastGeoLocalLightComponent::InitializeSceneProxyDescDynamicProperties()
{
	UpdateVisibilityInternal();
}

void FFastGeoLocalLightComponent::UpdateVisibility()
{
	if (UpdateVisibilityInternal())
	{
		MarkRenderStateDirty(true);
	}
}

bool FFastGeoLocalLightComponent::UpdateVisibilityInternal()
{
	bool bOldIsVisible = bIsVisible;
#if !UE_BUILD_SHIPPING
	bIsVisible = UFastGeoWorldSubsystem::IsFastGeoVisible();
#else
	bIsVisible = true;
#endif
	return bIsVisible != bOldIsVisible;
}