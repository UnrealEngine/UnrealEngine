// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/SparseArray.h"
#include "SceneExtensions.h"
#include "SkyLightSceneProxy.h"
#include "StateStream/RenderStateStreamConsumer.h"
#include "StateStream/SkyLightStateStream.h"
#include "Templates/UniquePtr.h"

/** Each sky light entity binds its index in FSkyLightSceneExtension::SkyLights (see FRenderStateStreamConsumer::IsQueryValid for which walks see it). */
DECLARE_STATE_STREAM_SCENE_DATA_ID(UE::StateStream::SkyLight::FEntity, int32);

/**
 * Runs the scene's sky light updates from the sky light state stream, once per scene update.
 * Owns the scene's sky lights: FReflectionEnvironmentSceneExtension::GetSkyLight() is the most recently registered one.
 *
 * Created entities get a proxy built from their components, their dirty components are written onto the proxy, and deleted entities are removed.
 */
class FSkyLightSceneExtension : public ISceneExtension
{
	DECLARE_SCENE_EXTENSION(RENDERER_API, FSkyLightSceneExtension);

public:
	using ISceneExtension::ISceneExtension;

	//~ Begin ISceneExtension interface
	virtual void InitExtension(FScene& InScene) override;
	//~ End ISceneExtension interface

	/** Applies the sky light state stream's adds, removals and updates. Called by FScene::Update. */
	void UpdateSceneSkyLights();

	/** SkyLight::FEntity::Serial of the scene's sky light, 0 without one: unlike its proxy's address, never reused. */
	uint64 GetActiveSerial() const;

private:
	struct FSkyLight
	{
		TUniquePtr<FSkyLightSceneProxy> Proxy;
		/** SkyLight::FEntity::Serial. */
		uint64 Serial;
	};

	/** Removes the deleted entities' sky lights. The ones created and deleted within one window are never added: they count as added and removed. */
	void RemoveSceneSkyLights(UE::StateStream::FRenderStateStreamConsumer& Consumer, bool& bAdded, bool& bRemoved);

	/** Builds and adds the created entities' sky lights. Returns whether a sky light was added. */
	bool AddSceneSkyLights(UE::StateStream::FRenderStateStreamConsumer& Consumer);

	/** Writes the dirty components onto the proxies. */
	void TransferStateStream(UE::StateStream::FRenderStateStreamConsumer& Consumer);

	/** The sky light with the highest serial, null without any. */
	const FSkyLight* FindMostRecentlyRegistered() const;

	/** Indexed by the scene data id bound to the entity. */
	TSparseArray<FSkyLight> SkyLights;
};
