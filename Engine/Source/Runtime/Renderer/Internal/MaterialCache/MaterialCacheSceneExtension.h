// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MaterialCacheMeshProcessor.h"
#include "MaterialCacheSceneData.h"
#include "SceneExtensions.h"
#include "PrimitiveComponentId.h"

class FPrimitiveSceneProxy;
class IAllocatedVirtualTexture;
struct FMaterialCacheSceneExtensionData;
struct FMaterialCachePrimitiveData;
struct FMaterialCacheProviderData;

class FMaterialCacheSceneExtension : public ISceneExtension
{
	DECLARE_SCENE_EXTENSION(RENDERER_API, FMaterialCacheSceneExtension);

public:
	FMaterialCacheSceneExtension(FScene& InScene);

	/** Get the scene proxy associated with a primitive id, nullptr if not found */
	FPrimitiveSceneProxy* GetSceneProxy(FPrimitiveComponentId PrimitiveComponentId) const;

	/** Get the primitive data associated with a primitive id, nullptr if not found */
	FMaterialCachePrimitiveData* GetPrimitiveData(FPrimitiveComponentId PrimitiveComponentId) const;

	/** Register a primitive component, overwrites any existing provider data */
	void Register(FPrimitiveComponentId PrimitiveComponentId, const FMaterialCacheProviderData& Data);

	/** Unregister a primitive component, if VirtualTexture is supplied, only de-registers with a matching texture */
	void Unregister(FPrimitiveComponentId PrimitiveComponentId, IAllocatedVirtualTexture* VirtualTexture = nullptr);

public:
	/** All pending entries, lifetime tied to the scene's renderer */
	TArray<FMaterialCachePendingEntry, SceneRenderingAllocator> PendingEntries;
	
public: /** ISceneExtension */
	static bool ShouldCreateExtension(FScene& Scene);
	virtual ISceneExtensionRenderer* CreateRenderer(FSceneRendererBase& InSceneRenderer, const FEngineShowFlags& EngineShowFlags) override;
	virtual ISceneExtensionUpdater* CreateUpdater() override;

private:
	TUniquePtr<FMaterialCacheSceneExtensionData> Data;
};
