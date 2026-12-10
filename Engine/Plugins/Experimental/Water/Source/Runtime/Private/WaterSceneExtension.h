// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "SceneExtensions.h"
#include "WaterRenderStageRegistry.h"
#include "Containers/Map.h"

class FSceneInterface;
class FWaterInputProxy;
class FWaterInputsProxy;

/** Scene owner of input proxies and registered stages. Frame scheduling is supplied by renderer integration. */
class FWaterSceneExtension : public ISceneExtension
{
	DECLARE_SCENE_EXTENSION(WATER_API, FWaterSceneExtension);

public:
	explicit FWaterSceneExtension(FScene& InScene);
	virtual ~FWaterSceneExtension() override;

	/** Resolve the extension, or null for scenes without a renderer. */
	static FWaterSceneExtension* Get(FSceneInterface* SceneInterface);

	/** Make the stage available to explicit GT updates and queue ownership transfer to RT. Duplicate stage types are rejected. */
	void RegisterStage_GameThread(FWaterStageRegistrationHandle Handle, TUniquePtr<IWaterRenderStage> Stage);

	/** Stop GT updates immediately and queue RT removal after earlier work. */
	void UnregisterStage_GameThread(FWaterStageRegistrationHandle Handle);

	/** Dispatch game-thread stage updates in execution order when called by renderer integration. Registration cannot change during these hooks. */
	void UpdateStages_GameThread(const FWaterStageUpdateContext& Context);

	/** Borrow the exact stage type on the render thread; null if absent. */
	IWaterRenderStage* FindStageByType_RT(FWaterStageTypeId TypeId) const;

	/** Add or replace one authored input; null removes it. Other authored and stage-owned inputs retain their registrations. */
	void SetWaterInputProxy_RenderThread(uint64 RegistrationId, TUniquePtr<FWaterInputProxy> Proxy);

private:
	friend class FWaterInputPublicationTest;
	friend class FWaterGenerationContextTest;

	/** Owns stage implementations on the render thread. */
	FWaterRenderStageRegistry RenderStages;

	/** Borrowed until GT removal queues RT destruction. Never access the RT registry from GT. */
	struct FGameThreadStage
	{
		FWaterStageRegistrationHandle Handle;
		FWaterStageTypeId TypeId;
		int32 Order;
		IWaterRenderStage* Implementation;
	};
	TArray<FGameThreadStage> GameThreadStages;

	/** Guards against stage mutation from an update hook. */
	bool bUpdatingStages_GT = false;

	/** Shared with generation contexts and scoped registrations. */
	TSharedPtr<FWaterInputsProxy> WaterInputsProxy;

	/** Component registration IDs own their RT tokens independently of stage-created inputs. */
	TMap<uint64, FWaterInputHandle> AuthoredInputHandles;
};
