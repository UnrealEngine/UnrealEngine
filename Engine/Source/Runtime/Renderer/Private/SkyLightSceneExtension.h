// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/SparseArray.h"
#include "SceneExtensions.h"
#include "StateStream/RenderStateStreamConsumer.h"
#include "StateStream/SkyLightStateStream.h"

class FSkyLightSceneProxy;

/** Each sky light entity binds its index in FSkyLightSceneExtension::SkyLights (see FRenderStateStreamConsumer::IsQueryValid for which walks see it). */
DECLARE_STATE_STREAM_SCENE_DATA_ID(UE::StateStream::SkyLight::FEntity, int32);

/**
 * Runs the scene's sky light updates from the sky light state stream, once per scene update.
 * Owns the scene's sky lights: FReflectionEnvironmentSceneExtension::GetSkyLight() is the most recently registered one.
 *
 * Created entities carrying a SkyLight::FProxyComponent are added, their dirty components are written onto the proxy, and deleted entities are removed.
 */
class FSkyLightSceneExtension : public ISceneExtension
{
	DECLARE_SCENE_EXTENSION(RENDERER_API, FSkyLightSceneExtension);

public:
	using ISceneExtension::ISceneExtension;
	virtual ~FSkyLightSceneExtension() override;

	//~ Begin ISceneExtension interface
	virtual void InitExtension(FScene& InScene) override;
	//~ End ISceneExtension interface

	/** Applies the sky light state stream's adds, removals and updates. Called by FScene::Update. */
	void UpdateSceneSkyLights();

private:
	struct FSkyLight
	{
		FSkyLightSceneProxy* Proxy;
		/** SkyLight::FEntity::Serial. */
		uint64 Serial;
	};

	/** Removes the deleted entities' sky lights. The ones created and deleted within one window are never added: their proxies are deleted and they count as added and removed. */
	void RemoveSceneSkyLights(UE::StateStream::FRenderStateStreamConsumer& Consumer, bool& bAdded, bool& bRemoved);

	/** Adds the created entities that carry a proxy. Returns whether a sky light was added. */
	bool AddSceneSkyLights(UE::StateStream::FRenderStateStreamConsumer& Consumer);

	/** Writes the dirty components onto the proxies. */
	void TransferStateStream(UE::StateStream::FRenderStateStreamConsumer& Consumer);

	/** The sky light with the highest serial, null without any. */
	FSkyLightSceneProxy* FindMostRecentlyRegistered() const;

	/** Indexed by the scene data id bound to the entity. */
	TSparseArray<FSkyLight> SkyLights;
};
