// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SkyLightSceneExtension.h"

#include "ReflectionEnvironmentSceneExtension.h"
#include "ScenePrivate.h"
#include "StateStream/StateStreamRenderInterface.h"
#include "StateStream/StateStreamSceneExtension.h"

IMPLEMENT_SCENE_EXTENSION(FSkyLightSceneExtension);

using FSkyLightEntity = UE::StateStream::SkyLight::FEntity;
using FSkyLightContext = UE::StateStream::TRenderConsumerContext<FSkyLightEntity>;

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

	// Before the add pass and the blend walk read it, on every frame blending toward the tagged tick. The tag walk goes by entity, bound or not.
	Consumer->ForeachTaggedEntities<UE::StateStream::SkyLight::FSnapBlendTag>([Consumer](const FSkyLightEntity&, const FSkyLightContext& Context)
	{
		Consumer->SnapComponentData<FSkyLightEntity, UE::StateStream::SkyLight::FBlendComponent>(Context.EntityIndex);
	}, UE::StateStream::ETagWindow::Blended);

	bAdded |= AddSceneSkyLights(*Consumer);
	TransferStateStream(*Consumer);

	if (bAdded || bRemoved)
	{
		const FSkyLight* MostRecent = FindMostRecentlyRegistered();
		Scene.GetExtension<FReflectionEnvironmentSceneExtension>().SetSkyLight(MostRecent ? MostRecent->Proxy.Get() : nullptr, bAdded);
	}
}

uint64 FSkyLightSceneExtension::GetActiveSerial() const
{
	const FSkyLight* MostRecent = FindMostRecentlyRegistered();
	return MostRecent ? MostRecent->Serial : 0;
}

const FSkyLightSceneExtension::FSkyLight* FSkyLightSceneExtension::FindMostRecentlyRegistered() const
{
	const FSkyLight* MostRecent = nullptr;
	for (const FSkyLight& SkyLight : SkyLights)
	{
		if (!MostRecent || SkyLight.Serial > MostRecent->Serial)
		{
			MostRecent = &SkyLight;
		}
	}
	return MostRecent;
}

void FSkyLightSceneExtension::RemoveSceneSkyLights(UE::StateStream::FRenderStateStreamConsumer& Consumer, bool& bAdded, bool& bRemoved)
{
	Consumer.ForeachDeletedEntities([this, &Consumer, &bRemoved](const FSkyLightEntity&, const FSkyLightContext& Context)
	{
		const int32 SkyLightId = Context.SceneDataId;
		// Never added (created and deleted within one window): reported below.
		if (SkyLightId == INDEX_NONE)
		{
			return;
		}
		SkyLights.RemoveAt(SkyLightId);
		bRemoved = true;
		// Its id is freed: a stale binding would hide a recreated entity from the created walk.
		Consumer.RemoveRenderData<FSkyLightEntity>(Context.EntityIndex);
	});

	// Created and deleted within one window: never added, still reported as added and removed, as the sky light registered and
	// unregistered between two scene updates was. Without settings it was an aborted (AutoRTFM) creation, which never registered.
	Consumer.ForeachFilteredComponents(UE::StateStream::Filter::Created && UE::StateStream::Filter::Deleted && UE::StateStream::Filter::Valid<UE::StateStream::SkyLight::FSettingsComponent>,
		[&bAdded, &bRemoved](const UE::StateStream::TComponentIterator<FSkyLightEntity>&, const FSkyLightContext&)
	{
		bAdded = true;
		bRemoved = true;
	});
}

bool FSkyLightSceneExtension::AddSceneSkyLights(UE::StateStream::FRenderStateStreamConsumer& Consumer)
{
	using namespace UE::StateStream::SkyLight;
	bool bAdded = false;

	// Created walks only report unbound entities, so each sky light is added once. The component writes all of these at creation.
	Consumer.ForeachFilteredComponents(
		UE::StateStream::Filter::Created && UE::StateStream::Filter::Valid<FSettingsComponent> && UE::StateStream::Filter::Valid<FColorComponent> && UE::StateStream::Filter::Valid<FOcclusionComponent> && UE::StateStream::Filter::Valid<FTransformComponent> && UE::StateStream::Filter::Valid<FBlendComponent>,
		[this, &Consumer, &bAdded](const UE::StateStream::TComponentIterator<FSkyLightEntity>& ComponentIterator, const FSkyLightContext& Context)
	{
		if (Context.bIsDeleted)
		{
			return;
		}
		TUniquePtr<FSkyLightSceneProxy> Proxy = MakeUnique<FSkyLightSceneProxy>(
			ComponentIterator.GetComponentData<FSettingsComponent>(),
			ComponentIterator.GetComponentData<FColorComponent>(), 
			ComponentIterator.GetComponentData<FOcclusionComponent>(),
			ComponentIterator.GetComponentData<FTransformComponent>());
		// On the render thread: the capture commands queued before this update wrote the results it blends.
		Proxy->Initialize(ComponentIterator.GetComponentData<FBlendComponent>().BlendFraction);
		// The walk follows entity indices, which are reused: the serial keeps the registration order.
		const int32 SkyLightId = SkyLights.Add({ MoveTemp(Proxy), ComponentIterator.GetEntityData().Serial });
		Consumer.AddRenderData<FSkyLightEntity>(Context.EntityIndex, SkyLightId);
		bAdded = true;
	});

	return bAdded;
}

void FSkyLightSceneExtension::TransferStateStream(UE::StateStream::FRenderStateStreamConsumer& Consumer)
{
	// Dirty walks only report bound entities. bIsCreated: the add pass already read the latest values (Blend would re-run Initialize).
	Consumer.ForeachDirtyComponents([this](const UE::StateStream::SkyLight::FColorComponent& ComponentData, const FSkyLightContext& Context)
	{
		if (Context.bIsCreated)
		{
			return;
		}
		FSkyLightSceneProxy* Proxy = SkyLights[Context.SceneDataId].Proxy.Get();
		Proxy->LightColor = ComponentData.LightColor;
		Proxy->IndirectLightingIntensity = ComponentData.IndirectLightingIntensity;
		Proxy->VolumetricScatteringIntensity = ComponentData.VolumetricScatteringIntensity;
		Proxy->LowerHemisphereColor = ComponentData.LowerHemisphereColor;
	});

	Consumer.ForeachDirtyComponents([this](const UE::StateStream::SkyLight::FOcclusionComponent& ComponentData, const FSkyLightContext& Context)
	{
		if (Context.bIsCreated)
		{
			return;
		}
		FSkyLightSceneProxy* Proxy = SkyLights[Context.SceneDataId].Proxy.Get();
		Proxy->Contrast = ComponentData.Contrast;
		Proxy->OcclusionExponent = ComponentData.OcclusionExponent;
		Proxy->MinOcclusion = ComponentData.MinOcclusion;
		Proxy->OcclusionTint = ComponentData.OcclusionTint;
	});

	Consumer.ForeachDirtyComponents([this](const UE::StateStream::SkyLight::FTransformComponent& ComponentData, const FSkyLightContext& Context)
	{
		if (Context.bIsCreated)
		{
			return;
		}
		SkyLights[Context.SceneDataId].Proxy->CapturePosition = ComponentData.CapturePosition;
	});

	Consumer.ForeachDirtyComponents([this](const UE::StateStream::SkyLight::FBlendComponent& ComponentData, const FSkyLightContext& Context)
	{
		if (Context.bIsCreated)
		{
			return;
		}
		SkyLights[Context.SceneDataId].Proxy->Initialize(ComponentData.BlendFraction);
	});

#if WITH_EDITOR
	// Also on creation: the proxy is built without it.
	Consumer.ForeachDirtyComponents([this](const UE::StateStream::SkyLight::FEditorStatusComponent& ComponentData, const FSkyLightContext& Context)
	{
		FSkyLightSceneProxy* Proxy = SkyLights[Context.SceneDataId].Proxy.Get();
		Proxy->SecondsToNextIncompleteCapture = ComponentData.SecondsToNextIncompleteCapture;
		Proxy->bCubemapSkyLightWaitingForCubeMapTexture = ComponentData.bCubemapSkyLightWaitingForCubeMapTexture;
		Proxy->bCaptureSkyLightWaitingForShaders = ComponentData.bCaptureSkyLightWaitingForShaders;
		Proxy->bCaptureSkyLightWaitingForMeshesOrTextures = ComponentData.bCaptureSkyLightWaitingForMeshesOrTextures;
	});
#endif
}
