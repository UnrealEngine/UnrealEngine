// Copyright Epic Games, Inc. All Rights Reserved.

#include "Materials/MaterialHost.h"
#include "Materials/MaterialBuildHost.h"
#include "Materials/MaterialCookHost.h"

#include "RHI.h"
#include "VirtualTexturing.h"

namespace EMaterialQualityLevel
{
	enum Type : uint8
	{
		Low,
		High,
		Medium,
		Epic,
		Num
	};
}

namespace UE::Materials
{

// Safe no-op hosts for processes running without Engine / shader compilation / cooking.
static struct FDefaultMaterialHost final : IMaterialHost
{
	virtual FVector4 GetRuntimeVirtualTextureUniformParameter(const URuntimeVirtualTexture&, int32) override { return FVector4::Zero(); }
	virtual IAllocatedVirtualTexture* GetAllocatedVirtualTexture(const URuntimeVirtualTexture&) override { return nullptr; }
	virtual bool IsRuntimeVirtualTextureLayerSRGB(const URuntimeVirtualTexture&, int32) override { return false; }
	virtual FVirtualTextureProducerHandle GetRuntimeVirtualTextureProducerHandle(const URuntimeVirtualTexture&) override { return FVirtualTextureProducerHandle(); }

	virtual void GetVirtualTexture2DLayout(const FVirtualTexture2DResource&, FVirtualTextureProducerHandle& OutProducer, uint32& OutTileSize, uint32& OutBorderSize, bool& OutSRGB, FRHISamplerState*& OutSampler) override
	{
		OutProducer = FVirtualTextureProducerHandle();
		OutTileSize = 0;
		OutBorderSize = 0;
		OutSRGB = false;
		OutSampler = nullptr;
	}

	virtual FIntVector GetSparseVolumeTextureSize(const USparseVolumeTexture&) override { return FIntVector::ZeroValue; }
	virtual FVector4 GetSparseVolumeTextureUniformParameter(const USparseVolumeTexture&, int32) override { return FVector4::Zero(); }
	virtual bool GetSparseVolumeTexturePackedUniforms(const USparseVolumeTexture&, FUintVector4& Out0, FUintVector4& Out1) override
	{
		Out0 = FUintVector4(ForceInitToZero);
		Out1 = FUintVector4(ForceInitToZero);
		return false;
	}
	virtual bool GetSparseVolumeTextureRenderTextures(const USparseVolumeTexture&, FRHITexture*& OutPageTable, FRHITexture*& OutTileDataA, FRHITexture*& OutTileDataB) override
	{
		OutPageTable = nullptr;
		OutTileDataA = nullptr;
		OutTileDataB = nullptr;
		return false;
	}

	virtual FRHIResourceCollection* GetBindlessTextureCollectionRHI(const UTextureCollection&) override { return nullptr; }
	virtual bool IsVirtualTextureCollection(const UTextureCollection&) override { return false; }
	virtual bool GetVirtualTextureCollectionUniform(const UTextureCollection&, UE::HLSL::FIndirectVirtualTextureUniform&) override { return false; }
	virtual bool GetVirtualTextureCollectionResources(const UTextureCollection&, FRHIShaderResourceView*& OutCollection, FRHITexture*& OutPageTable, FRHIShaderResourceView*& OutPhysicalTexture) override
	{
		OutCollection = nullptr;
		OutPageTable = nullptr;
		OutPhysicalTexture = nullptr;
		return false;
	}
	virtual bool GetVirtualTextureCollectionProducerHandle(const UTextureCollection&, FVirtualTextureProducerHandle& OutHandle) override
	{
		OutHandle = FVirtualTextureProducerHandle();
		return false;
	}
	virtual void AppendTextureCollectionTextures(const UTextureCollection&, TArray<UTexture*>&) override {}
	virtual UTextureCollection* CastToTextureCollection(UObject*) override { return nullptr; }
	virtual URuntimeVirtualTexture* CastToRuntimeVirtualTexture(UObject*) override { return nullptr; }
	virtual USparseVolumeTexture* CastToSparseVolumeTexture(UObject*) override { return nullptr; }

	virtual FGuid GetParameterCollectionStateId(const UMaterialParameterCollection&) override { return FGuid(); }
	virtual bool IsParameterCollectionInstanceOf(const UMaterialParameterCollection&, const FGuid&) override { return false; }

	virtual UObject* GetFontPageTexture(const UFont&, int32) override { return nullptr; }
	virtual UObject* AsUObject(URuntimeVirtualTexture*) override { return nullptr; }
	virtual UObject* AsUObject(USparseVolumeTexture*) override { return nullptr; }

	virtual FUintVector4 GetMaterialCacheTagUniformData(const FGuid&) override { return FUintVector4(ForceInitToZero); }
	virtual FMaterialCacheTagBindingView GetMaterialCacheTagBindingData(const FGuid&) override { return FMaterialCacheTagBindingView(); }
	virtual void GetMaterialCacheFieldUniformData(const UMaterialCacheField*, FUintVector4 (&OutPackedEntry)[8]) override
	{
		for (FUintVector4& Entry : OutPackedEntry)
		{
			Entry = FUintVector4(ForceInitToZero);
		}
	}
	virtual void AddMaterialCacheTagInvalidationCallback(const FGuid&, void (*)(void*), void*) override {}
	virtual void AddMaterialCacheFieldInvalidationCallback(void (*)(void*), void*) override {}
	virtual void RemoveMaterialCacheInvalidationCallbacks(void*) override {}

	virtual bool IsEngineInitialized() override { return false; }
	virtual EMaterialQualityLevel::Type GetCachedMaterialQualityLevel() override { return EMaterialQualityLevel::High; }
	virtual ERHIFeatureLevel::Type GetWorldFeatureLevel(const UObject&) override { return GMaxRHIFeatureLevel; }
	virtual bool IsSelectionShown(const FSceneView&) override { return false; }
	virtual void RecreateAllRenderStates() override {}
	virtual bool IsSimpleStreamableAssetManagerEnabled() override { return false; }
	virtual void FastForceTextureFullyResident(UTexture&) override {}
	virtual UMaterialShaderQualitySettings* GetMaterialShaderQualitySettings() override { return nullptr; }
	virtual void GetWorldGroupSamplerStates(FRHISamplerState*& OutWrap, FRHISamplerState*& OutClamp) override
	{
		OutWrap = nullptr;
		OutClamp = nullptr;
	}
	virtual bool ShouldCreateShadersOnLoad() override { return false; }
	virtual bool ShouldUseMaterialTextureStreamingData() override { return false; }
	virtual bool HasRenderTracePhysicalMaterialOutputs(const UMaterial&) override { return false; }
	virtual void CopyEngineParameters(UMaterialInstanceDynamic&, const UMaterialInstance&) override {}
	virtual void CopyEngineParameterOverrides(UMaterialInstanceDynamic&, const UMaterialInstance&) override {}

	virtual IAllocatedVirtualTexture* AllocateVirtualTexture(FRHICommandListBase&, const FAllocatedVTDescription&) override { return nullptr; }
	virtual void DestroyVirtualTexture(IAllocatedVirtualTexture*) override {}
	virtual void AddVirtualTextureProducerDestroyedCallback(const FVirtualTextureProducerHandle&, FVTProducerDestroyedFunction*, void*) override {}
	virtual uint32 RemoveAllVirtualTextureProducerDestroyedCallbacks(const void*) override { return 0; }
	virtual void FlushVirtualTextureCache() override {}
	virtual void InvalidatePathTracedOutputForMaterialParameter() override {}
	virtual void NotifyMaterialFallbackProxiesMaterialized(TConstArrayView<const UMaterialInterface*>, bool) override {}

	virtual void SyncMaterialRenderProxyProfiles(UMaterialInterface&, FMaterialRenderProxy&) override {}

	virtual bool IsPSOShaderPreloadingEnabled() override { return false; }
	virtual void PrecachePostLoadPSOs(UMaterialInterface&) override {}
	virtual void PrecacheFallbackMaterialPSOs(UMaterialInterface*) override {}
	virtual FMaterialPSOPrecacheRequestID PrecacheMaterialPSOs(ERHIFeatureLevel::Type, FMaterial*, const FPSOPrecacheVertexFactoryData&, const FPSOPrecacheParams&, EPSOPrecachePriority, FGraphEventArray&) override { return INDEX_NONE; }
	virtual void ReleasePSOPrecacheData(TConstArrayView<FMaterialPSOPrecacheRequestID>) override {}
	virtual void CollectPSOPrecacheData(const FMaterialShaderMap&, const FMaterialPSOPrecacheParams&, FPSOPrecacheDataArray&) override {}
	virtual IMaterialOnDemandShaderProvider* GetOnDemandShaderProvider() override { return nullptr; }
#if WITH_ODSC
	virtual bool IsODSCActive() override { return false; }
	virtual FMaterialShaderMap* FindODSCMaterialShaderMap(const FString&, const FMaterialShaderMapId&) override { return nullptr; }
	virtual void RegisterODSCMaterialShaderMaps(const FString&, TConstArrayView<FMaterialShaderMap*>) override {}
	virtual void UnregisterODSCMaterialName(const FMaterial*) override {}
	virtual void RegisterODSCMaterialInstance(const UMaterialInstance*) override {}
	virtual void UnregisterODSCMaterialInstance(const UMaterialInstance*) override {}
#endif
	virtual void RegisterCookedShaderStats(uint32, float, EShaderPlatform, const FString&, const FString&) override {}

#if WITH_EDITOR
	virtual void NotifyMaterialChanged(UMaterialInterface*) override {}
	virtual void NotifyReferencedTextureChanged(UMaterialInterface*) override {}
	virtual void NotifyMaterialDestroyed(UMaterialInterface*) override {}
	virtual void OnMaterialInvalidated(FMaterialRenderProxy*) override {}
	virtual void QueueLateShaderMaterialRecompile(const FMaterial*) override {}
	virtual void FinishTextureCompilation(TArrayView<UTexture*>) override {}
	virtual void SubmitRemainingJobsForWorld(UWorld*, EMaterialShaderPrecompileMode) override {}
	virtual bool IsRunningUserConstructionScript(const UObject&) override { return false; }
	virtual void UpdateAtlasPositionScalars(TArray<FScalarParameterValue>&) override {}
	virtual void RecompileMaterialWithDependents(UMaterialInterface&) override {}
#endif
} GDefaultMaterialHost;

static IMaterialHost* GMaterialHost = &GDefaultMaterialHost;

void SetMaterialHost(IMaterialHost* Host)
{
	GMaterialHost = Host ? Host : &GDefaultMaterialHost;
}

IMaterialHost& GetMaterialHost()
{
	return *GMaterialHost;
}

// Default build host: IsMaterialMapDDCEnabled() returns false so a process without a build host never attempts PostLoad compilation.
static struct FDefaultMaterialBuildHost final : IMaterialBuildHost
{
	virtual bool IsMaterialMapDDCEnabled() override { return false; }
	virtual bool IsShaderCompilationSkipped() override { return true; }
	virtual bool AreShaderErrorsFatal() override { return false; }
	virtual void FinishAllShaderCompilation() override {}

	virtual uint64 GetExternalCodeReferencesHash(const FMaterialCachedExpressionData&) override { return 0; }

#if WITH_EDITOR
	virtual void AnalyzeMaterialCachedExpressionData(FMaterialCachedExpressionData&, UMaterial&, const FMaterialLayersFunctions*) override {}
	virtual void ValidateMaterialCachedExpressionData(FMaterialCachedExpressionData&, const UMaterialInterface&) override {}

	virtual void BeginCompileMeshMaterialShader(
		const FMeshMaterialShaderType&,
		EShaderCompileJobPriority,
		uint32,
		int32,
		EShaderPlatform,
		EShaderPermutationFlags,
		const FMaterial*,
		const FMaterialCompilationOutput&,
		FSharedShaderCompilerEnvironment*,
		const FVertexFactoryType*,
		TArray<TRefCountPtr<FShaderCommonCompileJob>>&,
		const FString&,
		const TCHAR*,
		const TCHAR*) override {}

	virtual void BeginCompileMeshMaterialShaderPipeline(
		EShaderCompileJobPriority,
		uint32,
		int32,
		EShaderPlatform,
		EShaderPermutationFlags,
		const FMaterial*,
		const FMaterialCompilationOutput&,
		FSharedShaderCompilerEnvironment*,
		const FVertexFactoryType*,
		const FShaderPipelineType*,
		TArray<TRefCountPtr<FShaderCommonCompileJob>>&,
		const FString&,
		const TCHAR*,
		const TCHAR*) override {}

	virtual FShader* FinishCompileMeshMaterialShader(
		const FMeshMaterialShaderType&,
		const FMaterialUniformView&,
		uint64,
		const FShaderCompileJob&,
		const FShaderPipelineType*,
		const FString&) override { return nullptr; }

	virtual void SetupMeshMaterialShaderCompileEnvironment(
		const FMeshMaterialShaderType&,
		EShaderPlatform,
		const FMaterialShaderParameters&,
		const FVertexFactoryType*,
		int32,
		EShaderPermutationFlags,
		FShaderCompilerEnvironment&) override {}

	virtual void RegenerateMICParameterStateId(UMaterialInstanceConstant&) override {}
	virtual uint32 GetMICParameterStateIdCRC(const UMaterialInstanceConstant&, uint32 CurrentCRC) override { return CurrentCRC; }
#endif // WITH_EDITOR
} GDefaultMaterialBuildHost;

static IMaterialBuildHost* GMaterialBuildHost = &GDefaultMaterialBuildHost;

void SetMaterialBuildHost(IMaterialBuildHost* Host)
{
	GMaterialBuildHost = Host ? Host : &GDefaultMaterialBuildHost;
}

IMaterialBuildHost& GetMaterialBuildHost()
{
	return *GMaterialBuildHost;
}

#if WITH_EDITOR
static struct FDefaultMaterialCookHost final : IMaterialCookHost
{
	virtual void IncrementMaterialCookStat() override {}
} GDefaultMaterialCookHost;

static IMaterialCookHost* GMaterialCookHost = &GDefaultMaterialCookHost;

void SetMaterialCookHost(IMaterialCookHost* Host)
{
	GMaterialCookHost = Host ? Host : &GDefaultMaterialCookHost;
}

IMaterialCookHost& GetMaterialCookHost()
{
	return *GMaterialCookHost;
}
#endif // WITH_EDITOR

} // namespace UE::Materials
