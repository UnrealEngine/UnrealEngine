// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SkyLightSceneExtension.h"

#include "ReflectionEnvironmentSceneExtension.h"
#include "SceneProxies/SkyLightSceneProxy.h"
#include "ScenePrivate.h"
#include "StateStream/StateStreamRenderInterface.h"
#include "StateStream/StateStreamSceneExtension.h"

IMPLEMENT_SCENE_EXTENSION(FSkyLightSceneExtension);

using FSkyLightEntity = UE::StateStream::SkyLight::FEntity;
using FSkyLightContext = UE::StateStream::TRenderConsumerContext<FSkyLightEntity>;

FSkyLightSceneExtension::~FSkyLightSceneExtension()
{
	// Entities the scene's last update did not see deleted: the scene owns their proxies.
	for (const FSkyLight& SkyLight : SkyLights)
	{
		delete SkyLight.Proxy;
	}
}

void FSkyLightSceneExtension::InitExtension(FScene& InScene)
{
	if (FStateStreamSceneExtension* StateStreamExtension = InScene.GetExtensionPtr<FStateStreamSceneExtension>())
	{
		StateStreamExtension->AddStateStreams<FSkyLightEntity>();
	}
}

void FSkyLightSceneExtension::UpdateSceneSkyLights()
{
	UE::StateStream::FRenderStateStreamConsumer* Consumer = UE::StateStream::GetRenderConsumer(&Scene);
	if (!Consumer)
	{
		return;
	}

	bool bAdded = false;
	bool bRemoved = false;
	RemoveSceneSkyLights(*Consumer, bAdded, bRemoved);
	bAdded |= AddSceneSkyLights(*Consumer);
	TransferStateStream(*Consumer);

	if (bAdded || bRemoved)
	{
		Scene.GetExtension<FReflectionEnvironmentSceneExtension>().SetSkyLight(FindMostRecentlyRegistered(), bAdded);
	}
}

FSkyLightSceneProxy* FSkyLightSceneExtension::FindMostRecentlyRegistered() const
{
	const FSkyLight* MostRecent = nullptr;
	for (const FSkyLight& SkyLight : SkyLights)
	{
		if (!MostRecent || SkyLight.Serial > MostRecent->Serial)
		{
			MostRecent = &SkyLight;
		}
	}
	return MostRecent ? MostRecent->Proxy : nullptr;
}

void FSkyLightSceneExtension::RemoveSceneSkyLights(UE::StateStream::FRenderStateStreamConsumer& Consumer, bool& bAdded, bool& bRemoved)
{
	Consumer.ForeachDeletedEntities([this, &Consumer, &bRemoved](const FSkyLightEntity&, const FSkyLightContext& Context)
	{
		const int32 SkyLightId = Context.SceneDataId;
		// Never added (created and deleted within one window): the created walk below deletes its proxy.
		if (SkyLightId == INDEX_NONE)
		{
			return;
		}
		delete SkyLights[SkyLightId].Proxy;
		SkyLights.RemoveAt(SkyLightId);
		bRemoved = true;
		// Its id is freed: a stale binding would hide a recreated entity from the created walk.
		Consumer.RemoveRenderData<FSkyLightEntity>(Context.EntityIndex);
	});

	// Created and deleted within one window: never added, and the scene owns its proxy.
	// Still reported as added and removed, as the sky light registered and unregistered between two scene updates was.
	Consumer.ForeachCreatedEntities([&Consumer, &bAdded, &bRemoved](const FSkyLightEntity&, const FSkyLightContext& Context)
	{
		UE::StateStream::SkyLight::FProxyComponent ProxyComponent;
		if (Context.bIsDeleted && Consumer.ExtractComponentData<FSkyLightEntity>(Context.EntityIndex, ProxyComponent) && ProxyComponent.SceneProxy)
		{
			delete ProxyComponent.SceneProxy;
			bAdded = true;
			bRemoved = true;
		}
	});
}

bool FSkyLightSceneExtension::AddSceneSkyLights(UE::StateStream::FRenderStateStreamConsumer& Consumer)
{
	bool bAdded = false;

	// Created walks only report unbound entities, so each sky light is added once.
	Consumer.ForeachCreatedEntities([this, &Consumer, &bAdded](const FSkyLightEntity& Entity, const FSkyLightContext& Context)
	{
		UE::StateStream::SkyLight::FProxyComponent ProxyComponent;
		if (Context.bIsDeleted || !Consumer.ExtractComponentData<FSkyLightEntity>(Context.EntityIndex, ProxyComponent) || !ProxyComponent.SceneProxy)
		{
			return;
		}
		ProxyComponent.SceneProxy->Initialize(ProxyComponent.SceneProxy->BlendFraction);
		// The walk follows entity indices, which are reused: the serial keeps the registration order.
		const int32 SkyLightId = SkyLights.Add({ ProxyComponent.SceneProxy, Entity.Serial });
		Consumer.AddRenderData<FSkyLightEntity>(Context.EntityIndex, SkyLightId);
		bAdded = true;
	});

	return bAdded;
}

void FSkyLightSceneExtension::TransferStateStream(UE::StateStream::FRenderStateStreamConsumer& Consumer)
{
	// Dirty walks only report bound entities.
	Consumer.ForeachDirtyComponents([this](const UE::StateStream::SkyLight::FColorComponent& ComponentData, const FSkyLightContext& Context)
	{
		FSkyLightSceneProxy* Proxy = SkyLights[Context.SceneDataId].Proxy;
		Proxy->LightColor = ComponentData.LightColor;
		Proxy->IndirectLightingIntensity = ComponentData.IndirectLightingIntensity;
		Proxy->VolumetricScatteringIntensity = ComponentData.VolumetricScatteringIntensity;
		Proxy->LowerHemisphereColor = ComponentData.LowerHemisphereColor;
	});

	Consumer.ForeachDirtyComponents([this](const UE::StateStream::SkyLight::FOcclusionComponent& ComponentData, const FSkyLightContext& Context)
	{
		FSkyLightSceneProxy* Proxy = SkyLights[Context.SceneDataId].Proxy;
		Proxy->Contrast = ComponentData.Contrast;
		Proxy->OcclusionExponent = ComponentData.OcclusionExponent;
		Proxy->MinOcclusion = ComponentData.MinOcclusion;
		Proxy->OcclusionTint = ComponentData.OcclusionTint;
	});

	Consumer.ForeachDirtyComponents([this](const UE::StateStream::SkyLight::FTransformComponent& ComponentData, const FSkyLightContext& Context)
	{
		SkyLights[Context.SceneDataId].Proxy->CapturePosition = ComponentData.CapturePosition;
	});

	Consumer.ForeachDirtyComponents([this](const UE::StateStream::SkyLight::FBlendComponent& ComponentData, const FSkyLightContext& Context)
	{
		SkyLights[Context.SceneDataId].Proxy->Initialize(ComponentData.BlendFraction);
	});

#if WITH_EDITOR
	Consumer.ForeachDirtyComponents([this](const UE::StateStream::SkyLight::FEditorStatusComponent& ComponentData, const FSkyLightContext& Context)
	{
		FSkyLightSceneProxy* Proxy = SkyLights[Context.SceneDataId].Proxy;
		Proxy->SecondsToNextIncompleteCapture = ComponentData.SecondsToNextIncompleteCapture;
		Proxy->bCubemapSkyLightWaitingForCubeMapTexture = ComponentData.bCubemapSkyLightWaitingForCubeMapTexture;
		Proxy->bCaptureSkyLightWaitingForShaders = ComponentData.bCaptureSkyLightWaitingForShaders;
		Proxy->bCaptureSkyLightWaitingForMeshesOrTextures = ComponentData.bCaptureSkyLightWaitingForMeshesOrTextures;
	});
#endif
}
