// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Engine/TextureRenderTarget2D.h"
#include "UObject/StrongObjectPtr.h"
#include "Modules/ModuleInterface.h"
#include "PixelFormat.h"
#include "SceneTypes.h"
#include "IMaterialBakingModule.h"
#include "MaterialBakingStructures.h"
#include "MaterialPropertyEx.h"
#include "Containers/Array.h"
#include "Math/IntPoint.h"

#define UE_API MATERIALBAKING_API

class UTextureRenderTarget2D;
class UMaterialOptions;
class UMaterialInterface;

class FExportMaterialProxy;
class FTextureRenderTargetResource;

struct FMaterialData; 
struct FMeshData;
struct FBakeOutput;

class FMaterialBakingModule : public IMaterialBakingModule
{
public:
	/** IModuleInterface overrides begin */
	UE_API virtual void StartupModule() override;
	UE_API virtual void ShutdownModule() override;
	/** IModuleInterface overrides end */

	/** Bakes out material properties according to MaterialSettings using MeshSettings and stores the output in Output */
	UE_API virtual void BakeMaterials(const TArray<FMaterialData*>& MaterialSettings, const TArray<FMeshData*>& MeshSettings, TArray<FBakeOutput>& Output) override;

	/** Bakes out material properties according to extended MaterialSettings using MeshSettings and stores the output in Output */
	UE_API virtual void BakeMaterials(const TArray<FMaterialDataEx*>& MaterialSettings, const TArray<FMeshData*>& MeshSettings, TArray<FBakeOutputEx>& Output) override;

	/** Bakes out material properties according to MaterialSettings using MeshSettings and stores the output in Output */
	UE_API virtual void BakeMaterials(const TArray<FMaterialData*>& MaterialSettings, const TArray<FMeshData*>& MeshSettings, FBakeOutput& Output) override;

	/** Bakes out material properties according to extended MaterialSettings using MeshSettings and stores the output in Output */
	UE_API virtual void BakeMaterials(const TArray<FMaterialDataEx*>& MaterialSettings, const TArray<FMeshData*>& MeshSettings, FBakeOutputEx& Output) override;

	/** Promps a slate window to allow the user to populate specific material baking settings used while baking out materials */
	UE_API virtual bool SetupMaterialBakeSettings(TArray<TWeakObjectPtr<UObject>>& OptionObjects, int32 NumLODs) override;

	/** 
	 * If bHDR is true, emissive color will additionally be output as raw HDR.
	 * 
	 * "Raw" in this context means not processed for border smearing or shrinking.
	 * 
	 * This global setting can be overridden on a request by adding an Emissive entry to PerPropertyOutputMode.
	 */
	UE_API virtual void SetEmissiveHDR(bool bHDR) override;

	/**
	 * Selects the linear bake mode for requests that specify EMaterialBakeLinearMode::Default.
	 * 
	 * Setting false preserves the historical behavior, where outputs such as Roughness, Metallic, 
	 * Specular and Ambient Occlusion incorrectly used sRGB space.
	 * 
	 * Setting true puts these outputs correctly in linear space.
	 */
	UE_API virtual void SetLinearBake(bool bCorrectLinear) override;

	/** Returns true if the SDR bake output of this property would be linear under the current settings. */
	UE_API virtual bool IsLinearBake(FMaterialPropertyEx Property) override;

	/** Obtain a CRC than can help trigger a rebake if code/global settings impacting the bake result change */
	UE_API virtual uint32 GetCRC() const override;

	/**
	 * Release cached resources without requiring garbage collection. 
	 * 
	 * Call on the game thread after baking has completed. The next bake recreates released resources.
	 */
	UE_API virtual void ReleaseResources() override;

protected:
	friend class FMaterialBakingProcessor;

	/* Creates and adds or reuses a RenderTarget from the pool */
	UE_API UTextureRenderTarget2D* CreateRenderTarget(const FMaterialDataEx& MaterialSettings, FMaterialPropertyEx InProperty, const FIntPoint& InTargetSize, bool bInUsePooledRenderTargets);

	EMaterialBakeOutputMode GetEffectiveOutputMode(const FMaterialDataEx& MaterialSettings, const FMaterialPropertyEx& Property) const;

	/* Resolves the effective render target pixel format for a property. */
	UE_API EPixelFormat GetEffectivePixelFormat(const FMaterialDataEx& MaterialSettings, const FMaterialPropertyEx& Property) const;

	bool IsLinearBakeForRequest(const FMaterialDataEx& MaterialSettings, const FMaterialPropertyEx& Property) const;
	FLinearColor GetEffectiveClearColor(const FMaterialDataEx& MaterialSettings, const FMaterialPropertyEx& Property) const;

	/* Creates and adds (or reuses a ExportMaterialProxy from the pool if MaterialBaking.UseMaterialProxyCaching is set to 1) */
	UE_API FExportMaterialProxy* CreateMaterialProxy(const FMaterialDataEx* MaterialSettings, const FMaterialPropertyEx& Property);

	/** Cleans up all cached material proxies in MaterialProxyPool */
	UE_API void CleanupMaterialProxies();

	/** Free up all pooled render targets */
	UE_API void CleanupRenderTargets();

	/** Callback for modified objects which should be removed from MaterialProxyPool in that case */
	UE_API void OnObjectModified(UObject* Object);

	/** Callback used to clear material proxy cache on garbage collection */
	UE_API void OnPreGarbageCollect();

private:
	bool AreMaterialSettingsValid(const TArray<FMaterialDataEx*>& MaterialSettings, bool bSingleOutput) const;

	/** Pool of available render targets, cached for re-using on consecutive property rendering */
	TArray<TStrongObjectPtr<UTextureRenderTarget2D>> RenderTargetPool;

	/** Pool of cached material proxies to optimize material baking workflow, stays resident when MaterialBaking.UseMaterialProxyCaching is set to 1 */
	typedef TWeakObjectPtr<UMaterialInterface>				FMaterialPoolKey;
	typedef TPair<FMaterialPropertyEx, FExportMaterialProxy*> FMaterialPoolValue;
	typedef TMultiMap<FMaterialPoolKey, FMaterialPoolValue, FDefaultSetAllocator, TWeakObjectPtrMapKeyFuncs<FMaterialPoolKey, FMaterialPoolValue, true /*bInAllowDuplicateKeys*/>> FMaterialPoolMap;
	FMaterialPoolMap MaterialProxyPool;

	/** Pixel formats to use for baking out specific material properties */
	TMap<FMaterialPropertyEx, EPixelFormat> PerPropertyFormat;

	EMaterialBakeLinearMode GlobalLinearBakeMode = EMaterialBakeLinearMode::Corrected;

	bool bEmissiveHDR;

	bool bIsBakingMaterials;
};

#undef UE_API
