// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Async/TaskGraphFwd.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "Math/IntVector.h"
#include "Math/Vector4.h"
#include "Misc/Guid.h"
#include "PSOPrecacheFwd.h"
#include "RHIDefinitions.h"
#include "RHIFeatureLevel.h"
#include "RHIShaderPlatform.h"
#include "VirtualTexturingFwd.h"

class FMaterial;
class FMaterialRenderProxy;
class FMaterialShaderMap;
class FMaterialShaderMapId;
class FRHICommandListBase;
class FRHIResourceCollection;
class FRHISamplerState;
class FRHIShaderResourceView;
class FRHITexture;
class FSceneView;
class FString;
class FVirtualTexture2DResource;
class IAllocatedVirtualTexture;
class IMaterialOnDemandShaderProvider;
class UFont;
class UMaterial;
class UMaterialCacheField;
class UMaterialInstance;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UMaterialParameterCollection;
class UMaterialShaderQualitySettings;
class UObject;
class URuntimeVirtualTexture;
class USparseVolumeTexture;
class UTexture;
class UTextureCollection;
class UWorld;

enum class EMaterialShaderPrecompileMode;
namespace EMaterialQualityLevel { enum Type : uint8; }

struct FScalarParameterValue;

namespace UE::HLSL
{
	struct FIndirectVirtualTextureUniform;
}

namespace UE::Materials
{

struct FMaterialCacheTagBindingView
{
	FRHIShaderResourceView* TagBufferSRV = nullptr;
	FRHITexture* PageTableSRV = nullptr;
	TArray<FRHIShaderResourceView*, TInlineAllocator<VIRTUALTEXTURE_SPACE_MAXLAYERS>> PhysicalTextureSRVs;
};

/**
 * What the Material runtime needs from the layers above RenderAssets (Engine).
 * Registered by Engine at startup via SetMaterialHost().
 * A process without Engine uses a safe no-op default host.
 */
class IMaterialHost
{
public:
	// 1. Engine-owned Render Assets (RVT, SVT, VT2D, TextureCollection, MPC, MaterialCache)
	virtual FVector4 GetRuntimeVirtualTextureUniformParameter(const URuntimeVirtualTexture& Texture, int32 Index) = 0;
	virtual IAllocatedVirtualTexture* GetAllocatedVirtualTexture(const URuntimeVirtualTexture& Texture) = 0;
	virtual bool IsRuntimeVirtualTextureLayerSRGB(const URuntimeVirtualTexture& Texture, int32 LayerIndex) = 0;
	virtual FVirtualTextureProducerHandle GetRuntimeVirtualTextureProducerHandle(const URuntimeVirtualTexture& Texture) = 0;

	virtual void GetVirtualTexture2DLayout(const FVirtualTexture2DResource& Resource, FVirtualTextureProducerHandle& OutProducer, uint32& OutTileSize, uint32& OutBorderSize, bool& OutSRGB, FRHISamplerState*& OutSampler) = 0;

	virtual FIntVector GetSparseVolumeTextureSize(const USparseVolumeTexture& Texture) = 0;
	virtual FVector4 GetSparseVolumeTextureUniformParameter(const USparseVolumeTexture& Texture, int32 Index) = 0;
	virtual bool GetSparseVolumeTexturePackedUniforms(const USparseVolumeTexture& Texture, FUintVector4& Out0, FUintVector4& Out1) = 0;
	virtual bool GetSparseVolumeTextureRenderTextures(const USparseVolumeTexture& Texture, FRHITexture*& OutPageTable, FRHITexture*& OutTileDataA, FRHITexture*& OutTileDataB) = 0;

	virtual FRHIResourceCollection* GetBindlessTextureCollectionRHI(const UTextureCollection& Collection) = 0;
	virtual bool IsVirtualTextureCollection(const UTextureCollection& Collection) = 0;
	virtual bool GetVirtualTextureCollectionUniform(const UTextureCollection& Collection, UE::HLSL::FIndirectVirtualTextureUniform& OutUniform) = 0;
	virtual bool GetVirtualTextureCollectionResources(const UTextureCollection& Collection, FRHIShaderResourceView*& OutCollection, FRHITexture*& OutPageTable, FRHIShaderResourceView*& OutPhysicalTexture) = 0;
	virtual bool GetVirtualTextureCollectionProducerHandle(const UTextureCollection& Collection, FVirtualTextureProducerHandle& OutHandle) = 0;
	virtual void AppendTextureCollectionTextures(const UTextureCollection& Collection, TArray<UTexture*>& OutTextures) = 0;
	virtual UTextureCollection* CastToTextureCollection(UObject* Object) = 0;
	virtual URuntimeVirtualTexture* CastToRuntimeVirtualTexture(UObject* Object) = 0;
	virtual USparseVolumeTexture* CastToSparseVolumeTexture(UObject* Object) = 0;

	virtual FGuid GetParameterCollectionStateId(const UMaterialParameterCollection& Collection) = 0;
	virtual bool IsParameterCollectionInstanceOf(const UMaterialParameterCollection& Collection, const FGuid& StateId) = 0;

	virtual UObject* GetFontPageTexture(const UFont& Font, int32 Page) = 0;
	virtual UObject* AsUObject(URuntimeVirtualTexture* Texture) = 0;
	virtual UObject* AsUObject(USparseVolumeTexture* Texture) = 0;

	virtual FUintVector4 GetMaterialCacheTagUniformData(const FGuid& TagGuid) = 0;
	virtual FMaterialCacheTagBindingView GetMaterialCacheTagBindingData(const FGuid& TagGuid) = 0;
	virtual void GetMaterialCacheFieldUniformData(const UMaterialCacheField* Field, FUintVector4 (&OutPackedEntry)[8]) = 0;
	virtual void AddMaterialCacheTagInvalidationCallback(const FGuid& TagGuid, void (*Callback)(void*), void* Baton) = 0;
	virtual void AddMaterialCacheFieldInvalidationCallback(void (*Callback)(void*), void* Baton) = 0;
	virtual void RemoveMaterialCacheInvalidationCallbacks(void* Baton) = 0;

	// 2. Engine Runtime State & Scene/Component Integration
	virtual bool IsEngineInitialized() = 0;
	virtual EMaterialQualityLevel::Type GetCachedMaterialQualityLevel() = 0;
	virtual ERHIFeatureLevel::Type GetWorldFeatureLevel(const UObject& Object) = 0;
	virtual bool IsSelectionShown(const FSceneView& View) = 0;
	virtual void RecreateAllRenderStates() = 0;
	virtual bool IsSimpleStreamableAssetManagerEnabled() = 0;
	virtual void FastForceTextureFullyResident(UTexture& Texture) = 0;
	virtual UMaterialShaderQualitySettings* GetMaterialShaderQualitySettings() = 0;
	virtual void GetWorldGroupSamplerStates(FRHISamplerState*& OutWrap, FRHISamplerState*& OutClamp) = 0;
	virtual bool ShouldCreateShadersOnLoad() = 0;
	virtual bool ShouldUseMaterialTextureStreamingData() = 0;
	virtual bool HasRenderTracePhysicalMaterialOutputs(const UMaterial& Material) = 0;
	virtual void CopyEngineParameters(UMaterialInstanceDynamic& Dst, const UMaterialInstance& Src) = 0;
	virtual void CopyEngineParameterOverrides(UMaterialInstanceDynamic& Dst, const UMaterialInstance& Src) = 0;

	// 2b. Optional Renderer Integration (safe no-op when Renderer is absent)
	virtual IAllocatedVirtualTexture* AllocateVirtualTexture(FRHICommandListBase& RHICmdList, const FAllocatedVTDescription& Desc) = 0;
	virtual void DestroyVirtualTexture(IAllocatedVirtualTexture* AllocatedVT) = 0;
	virtual void AddVirtualTextureProducerDestroyedCallback(const FVirtualTextureProducerHandle& Handle, FVTProducerDestroyedFunction* Function, void* Baton) = 0;
	virtual uint32 RemoveAllVirtualTextureProducerDestroyedCallbacks(const void* Baton) = 0;
	virtual void FlushVirtualTextureCache() = 0;
	virtual void InvalidatePathTracedOutputForMaterialParameter() = 0;
	virtual void NotifyMaterialFallbackProxiesMaterialized(TConstArrayView<const UMaterialInterface*> Instances, bool bInvalidateDependents) = 0;

	// 3. Engine-Owned Material Render Proxy Profiles
	virtual void SyncMaterialRenderProxyProfiles(UMaterialInterface& Material, FMaterialRenderProxy& Proxy) = 0;

	// 4. PSO Precaching, ODSC & Shader Stats
	virtual bool IsPSOShaderPreloadingEnabled() = 0;
	virtual void PrecachePostLoadPSOs(UMaterialInterface& Material) = 0;
	virtual void PrecacheFallbackMaterialPSOs(UMaterialInterface* Material) = 0;
	virtual FMaterialPSOPrecacheRequestID PrecacheMaterialPSOs(ERHIFeatureLevel::Type FeatureLevel, FMaterial* Material, const FPSOPrecacheVertexFactoryData& VertexFactoryData, const FPSOPrecacheParams& PrecachePSOParams, EPSOPrecachePriority Priority, FGraphEventArray& GraphEvents) = 0;
	virtual void ReleasePSOPrecacheData(TConstArrayView<FMaterialPSOPrecacheRequestID> RequestIDs) = 0;
	virtual void CollectPSOPrecacheData(const FMaterialShaderMap& ShaderMap, const FMaterialPSOPrecacheParams& PrecacheParams, FPSOPrecacheDataArray& OutPSOInitializers) = 0;
	virtual IMaterialOnDemandShaderProvider* GetOnDemandShaderProvider() = 0;
#if WITH_ODSC
	virtual bool IsODSCActive() = 0;
	virtual FMaterialShaderMap* FindODSCMaterialShaderMap(const FString& MaterialName, const FMaterialShaderMapId& ShaderMapId) = 0;
	virtual void RegisterODSCMaterialShaderMaps(const FString& MaterialName, TConstArrayView<FMaterialShaderMap*> ShaderMaps) = 0;
	virtual void UnregisterODSCMaterialName(const FMaterial* Material) = 0;
	virtual void RegisterODSCMaterialInstance(const UMaterialInstance* Instance) = 0;
	virtual void UnregisterODSCMaterialInstance(const UMaterialInstance* Instance) = 0;
#endif
	virtual void RegisterCookedShaderStats(uint32 NumShaders, float CompileTime, EShaderPlatform Platform, const FString& MaterialPath, const FString& DebugDescription) = 0;

#if WITH_EDITOR
	// 6. Editor Runtime Notifications & Misc
	virtual void NotifyMaterialChanged(UMaterialInterface* Material) = 0;
	virtual void NotifyReferencedTextureChanged(UMaterialInterface* Material) = 0;
	virtual void NotifyMaterialDestroyed(UMaterialInterface* Material) = 0;
	virtual void OnMaterialInvalidated(FMaterialRenderProxy* Proxy) = 0;
	virtual void QueueLateShaderMaterialRecompile(const FMaterial* Material) = 0;
	virtual void FinishTextureCompilation(TArrayView<UTexture*> Textures) = 0;
	virtual void SubmitRemainingJobsForWorld(UWorld* World, EMaterialShaderPrecompileMode CompileMode) = 0;
	virtual bool IsRunningUserConstructionScript(const UObject& Outer) = 0;
	virtual void UpdateAtlasPositionScalars(TArray<FScalarParameterValue>& ScalarParams) = 0;
	virtual void RecompileMaterialWithDependents(UMaterialInterface& Material) = 0;
#endif

protected:
	~IMaterialHost() = default;
};

/** Sets the Material host of the process. Must outlive material usage. */
RENDERASSETS_API void SetMaterialHost(IMaterialHost* Host);
RENDERASSETS_API IMaterialHost& GetMaterialHost();

} // namespace UE::Materials
