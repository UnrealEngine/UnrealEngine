// Copyright Epic Games, Inc. All Rights Reserved.

#include "Materials/MaterialHost.h"

#include "ComponentRecreateRenderStateContext.h"
#include "Components/ComponentInterfaces.h"
#include "Components/PrimitiveComponent.h"
#include "ContentStreaming.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "Engine/NeuralProfile.h"
#include "Engine/SpecularProfile.h"
#include "Engine/SubsurfaceProfile.h"
#include "Engine/Texture.h"
#include "Engine/TextureCollection.h"
#include "Engine/TextureStreamingTypes.h"
#include "Engine/ToonProfile.h"
#include "Engine/VirtualTextureCollection.h"
#include "Engine/World.h"
#include "EngineModule.h"
#include "GameFramework/Actor.h"
#include "GlobalShaderMapCompiling.h"
#include "IndirectVirtualTextureDefinitions.h"
#include "LocalVertexFactory.h"
#include "MaterialCache/IMaterialCacheFieldProvider.h"
#include "MaterialCache/IMaterialCacheTagProvider.h"
#include "MaterialShader.h"
#include "MaterialShaderQualitySettings.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Materials/MaterialBuildHost.h"
#include "Materials/MaterialCookHost.h"
#include "Materials/MaterialEngineData.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInstanceDynamicEngineData.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInterfaceEngineData.h"
#include "Materials/MaterialOnDemandShaders.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialRenderProxy.h"
#include "ObjectCacheContext.h"
#include "PipelineStateCache.h"
#include "PSOPrecache.h"
#include "PSOPrecacheMaterial.h"
#include "PSOPrecacheSettings.h"
#include "PSOPrecacheValidation.h"
#include "RendererInterface.h"
#include "RenderingThread.h"
#include "SceneManagement.h"
#include "SceneProxies/DecalSceneProxy.h"
#include "SceneTexturesConfig.h"
#include "SceneView.h"
#include "ShaderCompiler.h"
#include "SparseVolumeTexture/SparseVolumeTexture.h"
#include "Streaming/SimpleStreamableAssetManager.h"
#include "TextureResource.h"
#include "UObject/UObjectIterator.h"
#include "UnrealEngine.h"
#include "VT/RuntimeVirtualTexture.h"

#if WITH_ODSC
#include "ODSC/ODSCManager.h"
#endif

#if WITH_EDITOR
#include "Cooker/CookDependency.h"
#include "Curves/CurveLinearColor.h"
#include "Curves/CurveLinearColorAtlas.h"
#include "Materials/MaterialInstanceConstantBuildData.h"
#include "Misc/PackageAccessTracking.h"
#include "ObjectCacheEventSink.h"
#include "Rendering/StaticLightingSystemInterface.h"
#include "TextureCompiler.h"
#include "UObject/ICookInfo.h"
#endif

extern void QueueLateShaderMaterialRecompile(const FMaterial* Material);
extern TAutoConsoleVariable<int32> CVarStreamingUseMaterialData;

namespace UE::Materials::Private
{

extern uint64 ComputeExternalCodeReferencesHash(const FMaterialCachedExpressionData& CachedData);

#if WITH_EDITOR
extern void AnalyzeMaterialCachedExpressionDataImpl(FMaterialCachedExpressionData& CachedData, UMaterial& Material, const FMaterialLayersFunctions* LayersOverrides);
extern void ValidateMaterialCachedExpressionDataImpl(FMaterialCachedExpressionData& CachedData, const UMaterialInterface& Material);

extern void BeginCompileMeshMaterialShaderImpl(
	const FMeshMaterialShaderType& ShaderType,
	EShaderCompileJobPriority Priority,
	uint32 ShaderMapJobId,
	int32 PermutationId,
	EShaderPlatform Platform,
	EShaderPermutationFlags PermutationFlags,
	const FMaterial* Material,
	const FMaterialCompilationOutput& CompilationOutput,
	FSharedShaderCompilerEnvironment* MaterialEnvironment,
	const FVertexFactoryType* VertexFactoryType,
	TArray<TRefCountPtr<FShaderCommonCompileJob>>& NewJobs,
	const FString& DebugGroupName,
	const TCHAR* DebugDescription,
	const TCHAR* DebugExtension);

extern void BeginCompileMeshMaterialShaderPipelineImpl(
	EShaderCompileJobPriority Priority,
	uint32 ShaderMapJobId,
	int32 PermutationId,
	EShaderPlatform Platform,
	EShaderPermutationFlags PermutationFlags,
	const FMaterial* Material,
	const FMaterialCompilationOutput& CompilationOutput,
	FSharedShaderCompilerEnvironment* MaterialEnvironment,
	const FVertexFactoryType* VertexFactoryType,
	const FShaderPipelineType* ShaderPipeline,
	TArray<TRefCountPtr<FShaderCommonCompileJob>>& NewJobs,
	const FString& DebugGroupName,
	const TCHAR* DebugDescription,
	const TCHAR* DebugExtension);

extern FShader* FinishCompileMeshMaterialShaderImpl(
	const FMeshMaterialShaderType& ShaderType,
	const FMaterialUniformView& Uniforms,
	uint64 MaterialShaderMapHash,
	const FShaderCompileJob& CurrentJob,
	const FShaderPipelineType* ShaderPipelineType,
	const FString& InDebugDescription);

extern void SetupMeshMaterialShaderCompileEnvironmentImpl(
	const FMeshMaterialShaderType& ShaderType,
	EShaderPlatform Platform,
	const FMaterialShaderParameters& MaterialParameters,
	const FVertexFactoryType* VertexFactoryType,
	int32 PermutationId,
	EShaderPermutationFlags Flags,
	FShaderCompilerEnvironment& Environment);
#endif // WITH_EDITOR

static struct FEngineMaterialHost final : IMaterialHost
{
	FEngineMaterialHost()
	{
		SetMaterialHost(this);
	}

	virtual FVector4 GetRuntimeVirtualTextureUniformParameter(const URuntimeVirtualTexture& Texture, int32 Index) override
	{
		return Texture.GetUniformParameter(Index);
	}

	virtual IAllocatedVirtualTexture* GetAllocatedVirtualTexture(const URuntimeVirtualTexture& Texture) override
	{
		return Texture.GetAllocatedVirtualTexture();
	}

	virtual bool IsRuntimeVirtualTextureLayerSRGB(const URuntimeVirtualTexture& Texture, int32 LayerIndex) override
	{
		return Texture.IsLayerSRGB(LayerIndex);
	}

	virtual FVirtualTextureProducerHandle GetRuntimeVirtualTextureProducerHandle(const URuntimeVirtualTexture& Texture) override
	{
		return Texture.GetProducerHandle();
	}

	virtual void GetVirtualTexture2DLayout(const FVirtualTexture2DResource& Resource, FVirtualTextureProducerHandle& OutProducer, uint32& OutTileSize, uint32& OutBorderSize, bool& OutSRGB, FRHISamplerState*& OutSampler) override
	{
		OutProducer = Resource.GetProducerHandle();
		OutTileSize = Resource.GetTileSize();
		OutBorderSize = Resource.GetBorderSize();
		OutSRGB = Resource.bSRGB;
		OutSampler = Resource.SamplerStateRHI;
	}

	virtual FIntVector GetSparseVolumeTextureSize(const USparseVolumeTexture& Texture) override
	{
		return FIntVector(Texture.GetSizeX(), Texture.GetSizeY(), Texture.GetSizeZ());
	}

	virtual FVector4 GetSparseVolumeTextureUniformParameter(const USparseVolumeTexture& Texture, int32 Index) override
	{
		return Texture.GetUniformParameter(Index);
	}

	virtual bool GetSparseVolumeTexturePackedUniforms(const USparseVolumeTexture& Texture, FUintVector4& Out0, FUintVector4& Out1) override
	{
		if (const UE::SVT::FTextureRenderResources* RenderResources = Texture.GetTextureRenderResources())
		{
			RenderResources->GetPackedUniforms(Out0, Out1);
			return true;
		}
		Out0 = FUintVector4(ForceInitToZero);
		Out1 = FUintVector4(ForceInitToZero);
		return false;
	}

	virtual bool GetSparseVolumeTextureRenderTextures(const USparseVolumeTexture& Texture, FRHITexture*& OutPageTable, FRHITexture*& OutTileDataA, FRHITexture*& OutTileDataB) override
	{
		if (const UE::SVT::FTextureRenderResources* RenderResources = Texture.GetTextureRenderResources())
		{
			OutPageTable = RenderResources->GetPageTableTexture();
			OutTileDataA = RenderResources->GetPhysicalTileDataATexture();
			OutTileDataB = RenderResources->GetPhysicalTileDataBTexture();
			return true;
		}
		OutPageTable = nullptr;
		OutTileDataA = nullptr;
		OutTileDataB = nullptr;
		return false;
	}

	virtual FRHIResourceCollection* GetBindlessTextureCollectionRHI(const UTextureCollection& Collection) override
	{
		FTextureCollectionResource* Resource = Collection.GetResource();
		if (FBindlessTextureCollectionResource* BindlessResource = static_cast<FBindlessTextureCollectionResource*>(Resource))
		{
			return BindlessResource->GetResourceCollectionRHI();
		}
		return nullptr;
	}

	virtual bool IsVirtualTextureCollection(const UTextureCollection& Collection) override
	{
		return Collection.IsVirtualCollection();
	}

	virtual bool GetVirtualTextureCollectionUniform(const UTextureCollection& Collection, UE::HLSL::FIndirectVirtualTextureUniform& OutUniform) override
	{
		if (const FVirtualTextureCollectionResource* Resource = static_cast<const FVirtualTextureCollectionResource*>(Collection.GetResource()))
		{
			OutUniform = Resource->GetVirtualPackedUniform();
			return true;
		}
		return false;
	}

	virtual bool GetVirtualTextureCollectionResources(const UTextureCollection& Collection, FRHIShaderResourceView*& OutCollection, FRHITexture*& OutPageTable, FRHIShaderResourceView*& OutPhysicalTexture) override
	{
		if (const FVirtualTextureCollectionResource* VirtualResource = static_cast<const FVirtualTextureCollectionResource*>(Collection.GetResource()))
		{
			OutCollection = VirtualResource->GetVirtualCollectionRHI();
			OutPageTable = VirtualResource->GetVirtualPageTable();
			OutPhysicalTexture = VirtualResource->GetVirtualPhysicalTextureSRV();
			return true;
		}
		OutCollection = nullptr;
		OutPageTable = nullptr;
		OutPhysicalTexture = nullptr;
		return false;
	}

	virtual bool GetVirtualTextureCollectionProducerHandle(const UTextureCollection& Collection, FVirtualTextureProducerHandle& OutHandle) override
	{
		if (!ensure(Collection.IsVirtualCollection()))
		{
			return false;
		}
		const FVirtualTextureCollectionResource* Resource = static_cast<const FVirtualTextureCollectionResource*>(Collection.GetResource());
		if (!Resource || !ensure(!Resource->bIsBindless))
		{
			return false;
		}
		OutHandle = Resource->GetProducerHandle();
		return true;
	}

	virtual void AppendTextureCollectionTextures(const UTextureCollection& Collection, TArray<UTexture*>& OutTextures) override
	{
		for (UTexture* Texture : Collection.Textures)
		{
			if (Texture)
			{
				OutTextures.AddUnique(Texture);
			}
		}
	}

	virtual FGuid GetParameterCollectionStateId(const UMaterialParameterCollection& Collection) override
	{
		return Collection.StateId;
	}

	virtual bool IsParameterCollectionInstanceOf(const UMaterialParameterCollection& Collection, const FGuid& StateId) override
	{
		return Collection.IsInstanceOf(StateId);
	}

	virtual UObject* GetFontPageTexture(const UFont& Font, int32 Page) override
	{
		return Font.Textures.IsValidIndex(Page) ? Font.Textures[Page].Get() : nullptr;
	}

	virtual FUintVector4 GetMaterialCacheTagUniformData(const FGuid& TagGuid) override
	{
		return GetRendererModule().GetMaterialCacheTagProvider()->GetUniformData(TagGuid).PackedTableUniform;
	}

	virtual FMaterialCacheTagBindingView GetMaterialCacheTagBindingData(const FGuid& TagGuid) override
	{
		FMaterialCacheTagBindingView Out;
		const FMaterialCacheTagBindingData Data = GetRendererModule().GetMaterialCacheTagProvider()->GetBindingData(TagGuid);
		Out.TagBufferSRV = Data.TagBufferSRV;
		Out.PageTableSRV = Data.PageTableSRV;
		Out.PhysicalTextureSRVs.Append(Data.PhysicalTextureSRVs);
		return Out;
	}

	virtual void GetMaterialCacheFieldUniformData(const UMaterialCacheField* Field, FUintVector4 (&OutPackedEntry)[8]) override
	{
		const FMaterialCacheFieldUniformData Data = GetRendererModule().GetMaterialCacheFieldProvider()->GetUniformData(Field);
		static_assert(sizeof(Data.PackedEntry) == sizeof(OutPackedEntry));
		FMemory::Memcpy(OutPackedEntry, Data.PackedEntry, sizeof(OutPackedEntry));
	}

	virtual void AddMaterialCacheTagInvalidationCallback(const FGuid& TagGuid, void (*Callback)(void*), void* Baton) override
	{
		GetRendererModule().GetMaterialCacheTagProvider()->AddTagSceneInvalidationCallback(TagGuid, Callback, Baton);
	}

	virtual void AddMaterialCacheFieldInvalidationCallback(void (*Callback)(void*), void* Baton) override
	{
		GetRendererModule().GetMaterialCacheFieldProvider()->AddFieldInvalidationCallback(Callback, Baton);
	}

	virtual void RemoveMaterialCacheInvalidationCallbacks(void* Baton) override
	{
		IRendererModule& RendererModule = GetRendererModule();
		RendererModule.GetMaterialCacheTagProvider()->RemoveTagSceneInvalidationCallbacks(Baton);
		RendererModule.GetMaterialCacheFieldProvider()->RemoveFieldInvalidationCallbacks(Baton);
	}

	virtual bool IsEngineInitialized() override
	{
		return GEngine != nullptr;
	}

	virtual EMaterialQualityLevel::Type GetCachedMaterialQualityLevel() override
	{
		check(GetCachedScalabilityCVars().bInitialized);
		return GetCachedScalabilityCVars().MaterialQualityLevel;
	}

	virtual ERHIFeatureLevel::Type GetWorldFeatureLevel(const UObject& Object) override
	{
		const UWorld* World = Object.GetWorld();
		return World ? World->GetFeatureLevel() : GMaxRHIFeatureLevel;
	}

	virtual bool IsSelectionShown(const FSceneView& View) override
	{
		return View.Family && View.Family->EngineShowFlags.Selection;
	}

	virtual void RecreateAllRenderStates() override
	{
		if (GEngine)
		{
			FGlobalComponentRecreateRenderStateContext RecreateContext;
		}
	}

	virtual bool IsSimpleStreamableAssetManagerEnabled() override
	{
		return FSimpleStreamableAssetManager::IsEnabled();
	}

	virtual void FastForceTextureFullyResident(UTexture& Texture) override
	{
		IStreamingManager::Get().GetRenderAssetStreamingManager().FastForceFullyResident(&Texture);
	}

	virtual UMaterialShaderQualitySettings* GetMaterialShaderQualitySettings() override
	{
		return UMaterialShaderQualitySettings::Get();
	}

	virtual void GetWorldGroupSamplerStates(FRHISamplerState*& OutWrap, FRHISamplerState*& OutClamp) override
	{
		OutWrap = Wrap_WorldGroupSettings ? Wrap_WorldGroupSettings->SamplerStateRHI.GetReference() : nullptr;
		OutClamp = Clamp_WorldGroupSettings ? Clamp_WorldGroupSettings->SamplerStateRHI.GetReference() : nullptr;
	}

	virtual bool ShouldCreateShadersOnLoad() override
	{
		return ::CreateShadersOnLoad();
	}

	virtual bool ShouldUseMaterialTextureStreamingData() override
	{
		return ::CVarStreamingUseMaterialData.GetValueOnGameThread() != 0 && CVarStreamingUseNewMetrics.GetValueOnGameThread() != 0;
	}

	virtual bool HasRenderTracePhysicalMaterialOutputs(const UMaterial& Material) override
	{
		return Material.GetPartial<FMaterialEngineData>().GetRenderTracePhysicalMaterialOutputs().Num() > 0;
	}

	virtual void CopyEngineParameters(UMaterialInstanceDynamic& Dst, const UMaterialInstance& Src) override
	{
		FMaterialInstanceDynamicEngineData& EngineData = Dst.GetPartial<FMaterialInstanceDynamicEngineData>();
		for (const auto& It : Src.FontParameterValues)
		{
			EngineData.SetFontParameterValue(It.ParameterInfo.Name, It.FontValue, It.FontPage);
		}

		for (const auto& It : Src.TextureCollectionParameterValues)
		{
			EngineData.SetTextureCollectionParameterValue(It.ParameterInfo.Name, It.ParameterValue);
		}
	}

	virtual void CopyEngineParameterOverrides(UMaterialInstanceDynamic& Dst, const UMaterialInstance& Src) override
	{
		Dst.FontParameterValues = Src.FontParameterValues;
		Dst.TextureCollectionParameterValues = Src.TextureCollectionParameterValues;
	}

	virtual IAllocatedVirtualTexture* AllocateVirtualTexture(FRHICommandListBase& RHICmdList, const FAllocatedVTDescription& Desc) override
	{
		return GetRendererModule().AllocateVirtualTexture(RHICmdList, Desc);
	}

	virtual void DestroyVirtualTexture(IAllocatedVirtualTexture* AllocatedVT) override
	{
		GetRendererModule().DestroyVirtualTexture(AllocatedVT);
	}

	virtual void AddVirtualTextureProducerDestroyedCallback(const FVirtualTextureProducerHandle& Handle, FVTProducerDestroyedFunction* Function, void* Baton) override
	{
		GetRendererModule().AddVirtualTextureProducerDestroyedCallback(Handle, Function, Baton);
	}

	virtual uint32 RemoveAllVirtualTextureProducerDestroyedCallbacks(const void* Baton) override
	{
		return GetRendererModule().RemoveAllVirtualTextureProducerDestroyedCallbacks(Baton);
	}

	virtual void FlushVirtualTextureCache() override
	{
		GetRendererModule().FlushVirtualTextureCache();
	}

	virtual void InvalidatePathTracedOutputForMaterialParameter() override
	{
		GetRendererModule().InvalidatePathTracedOutput(PathTracing::EInvalidateReason::UpdateMaterialParameter);
	}

	virtual void NotifyMaterialFallbackProxiesMaterialized(TConstArrayView<const UMaterialInterface*> Instances, bool bInvalidateDependents) override
	{
		GetRendererModule().NotifyMaterialFallbackProxiesMaterialized(Instances, bInvalidateDependents);
	}

	virtual void SyncMaterialRenderProxyProfiles(UMaterialInterface& Material, FMaterialRenderProxy& Proxy) override
	{
		const FMaterialShadingModelField MaterialShadingModels = Material.GetShadingModels();
		const FMaterialInterfaceEngineData& EngineData = Material.GetPartial<FMaterialInterfaceEngineData>();

		// For better performance we only update SubsurfaceProfileRT if the feature is used and substrate is not enabled
		// When Substrate is enabled, this is ONLY used as an override for Subsurface Profile on material instance (override all Subsurface Profiles at once for now)
		if (UseSubsurfaceProfile(MaterialShadingModels) && !Substrate::IsSubstrateEnabled())
		{
			USubsurfaceProfile* LocalSubsurfaceProfile = EngineData.GetSubsurfaceProfile_Internal();

			FSubsurfaceProfileStruct Settings;
			if (LocalSubsurfaceProfile)
			{
				Settings = LocalSubsurfaceProfile->Settings;
			}

			FMaterialRenderProxy* InProxy = &Proxy;
			const UE::Materials::FMaterialProfileType* SubsurfaceType = SubsurfaceProfile::GetMaterialProfileType();
			ENQUEUE_RENDER_COMMAND(UpdateMaterialRenderProxySubsurface)(
			[Settings, LocalSubsurfaceProfile, SubsurfaceType, InProxy](FRHICommandListImmediate& RHICmdList)
			{
				if (LocalSubsurfaceProfile)
				{
					const uint32 AllocationId = GSubsurfaceProfileTextureObject.AddOrUpdateProfile(Settings, LocalSubsurfaceProfile);
					check(AllocationId >= 0 && AllocationId < MAX_SUBSURFACE_PROFILE_COUNT);
				}
				InProxy->SetSubsurfaceProfileRT({ SubsurfaceType, LocalSubsurfaceProfile });
			});
		}

		UMaterial* BaseMaterial = Material.GetMaterial();
		if (BaseMaterial && BaseMaterial->IsPostProcessMaterial())
		{
			struct FEntry
			{
				UNeuralProfile* Profile = nullptr;
				FNeuralProfileStruct Setting;
				FGuid Guid;
			};

			UNeuralProfile* LocalNeuralProfile = EngineData.GetNeuralProfile_Internal();

			if (LocalNeuralProfile)
			{
				FEntry Entry;
				Entry.Profile = LocalNeuralProfile;
				Entry.Setting = LocalNeuralProfile->Settings;
				Entry.Guid = LocalNeuralProfile->Guid;

				FMaterialRenderProxy* InProxy = &Proxy;
				const UE::Materials::FMaterialProfileRef NeuralRef{ NeuralProfile::GetMaterialProfileType(), LocalNeuralProfile };
				ENQUEUE_RENDER_COMMAND(UpdateMaterialRenderProxyNNEModelData)(
					[NeuralRef, InProxy, Entry, BaseMaterial](FRHICommandListImmediate& RHICmdList)
					{
						const uint32 AllocationId = NeuralProfile::AddOrUpdateProfile(Entry.Profile, Entry.Guid, Entry.Setting);
						check(AllocationId >= 0 && AllocationId < MAX_NEURAL_PROFILE_COUNT);

						BaseMaterial->NeuralProfileId = AllocationId;
						InProxy->SetNeuralProfileRT(NeuralRef);
					});
			}
		}

		if (Substrate::IsSubstrateEnabled())
		{
			FMaterialRenderProxy* InProxy = &Proxy;

			// Specular profiles
			{
				struct FEntry
				{
					USpecularProfile* Profile = nullptr;
					FSpecularProfileStruct Settings;
					const FTextureReference* Texture = nullptr;
					FGuid Guid;
				};
				TArray<FEntry> Entries;
				for (int32 It = 0, Count = EngineData.NumSpecularProfile_Internal(); It < Count; ++It)
				{
					FEntry& Entry = Entries.AddDefaulted_GetRef();
					Entry.Profile = EngineData.GetSpecularProfile_Internal(It);
					if (Entry.Profile)
					{
						Entry.Settings = Entry.Profile->Settings;
						Entry.Guid = Entry.Profile->Guid;
						if (!Entry.Settings.IsProcedural())
						{
							Entry.Texture = &Entry.Profile->Settings.Texture->TextureReference;
						}
					}
				}

				USpecularProfile* SpecularProfileOverride = EngineData.GetSpecularProfileOverride_Internal();
				if (Entries.Num() > 0 || SpecularProfileOverride)
				{
					const UE::Materials::FMaterialProfileType* SpecularType = SpecularProfile::GetMaterialProfileType();
					ENQUEUE_RENDER_COMMAND(UpdateMaterialRenderProxySpecular)(
					[InProxy, Entries, SpecularProfileOverride, SpecularType](FRHICommandListImmediate& RHICmdList)
					{
						for (const FEntry& Entry : Entries)
						{
							if (Entry.Profile)
							{
								const uint32 AllocationId = SpecularProfile::AddOrUpdateProfile(Entry.Profile, Entry.Guid, Entry.Settings, Entry.Texture);
								check(AllocationId >= 0 && AllocationId < MAX_SPECULAR_PROFILE_COUNT);
							}
							InProxy->AddSpecularProfileRT({ SpecularType, Entry.Profile });
						}

						if (SpecularProfileOverride)
						{
							const FTextureReference* SPOverrideTexture = nullptr;
							if (!SpecularProfileOverride->Settings.IsProcedural() && SpecularProfileOverride->Settings.Texture)
							{
								SPOverrideTexture = &SpecularProfileOverride->Settings.Texture->TextureReference;
							}

							SpecularProfile::AddOrUpdateProfile(SpecularProfileOverride, SpecularProfileOverride->Guid, SpecularProfileOverride->Settings, SPOverrideTexture);
						}

						InProxy->SetSpecularProfileOverrideRT({ SpecularType, SpecularProfileOverride });
					});
				}
			}

			// Subsurface profiles
			{
				struct FEntry
				{
					USubsurfaceProfile* Profile = nullptr;
					FSubsurfaceProfileStruct Settings;
					FName ParameterName;
				};
				TArray<FEntry> Entries;
				for (int32 It = 0, Count = EngineData.NumSubsurfaceProfileRoot_Internal(); It < Count; ++It)
				{
					FEntry& Entry = Entries.AddDefaulted_GetRef();
					Entry.Profile = EngineData.GetSubsurfaceProfileRoot_Internal(It);
					if (Entry.Profile)
					{
						Entry.Settings = Entry.Profile->Settings;
						Entry.ParameterName = SubsurfaceProfile::CreateSubsurfaceProfileParameterName(Entry.Profile);
					}
				}
				if (Entries.IsEmpty() && EngineData.GetSubsurfaceProfile_Internal() != nullptr)
				{
					FEntry& Entry = Entries.AddDefaulted_GetRef();
					Entry.Profile = EngineData.GetSubsurfaceProfile_Internal();
					if (Entry.Profile)
					{
						Entry.Settings = Entry.Profile->Settings;
						Entry.ParameterName = SubsurfaceProfile::CreateSubsurfaceProfileParameterName(Entry.Profile);
					}
				}

				USubsurfaceProfile* SubsurfaceProfileOverride = EngineData.GetSubsurfaceProfileOverride_Internal();
				FSubsurfaceProfileStruct SubsurfaceProfileOverrideSettings;
				if (SubsurfaceProfileOverride)
				{
					SubsurfaceProfileOverrideSettings = SubsurfaceProfileOverride->Settings;
				}

				const UE::Materials::FMaterialProfileType* SubsurfaceType = SubsurfaceProfile::GetMaterialProfileType();
				ENQUEUE_RENDER_COMMAND(UpdateMaterialRenderProxySubsurfaceProfiles)(
				[InProxy, Entries, SubsurfaceProfileOverride, SubsurfaceProfileOverrideSettings, SubsurfaceType](FRHICommandListImmediate& RHICmdList)
				{
					InProxy->ClearSubsurfaceProfileRT();
					for (const FEntry& Entry : Entries)
					{
						if (Entry.Profile)
						{
							const uint32 AllocationId = GSubsurfaceProfileTextureObject.AddOrUpdateProfile(Entry.Settings, Entry.Profile);
							check(AllocationId >= 0 && AllocationId < MAX_SUBSURFACE_PROFILE_COUNT);
						}
						InProxy->AddSubsurfaceProfileRT({ SubsurfaceType, Entry.Profile }, Entry.ParameterName);
					}

					if (SubsurfaceProfileOverride)
					{
						GSubsurfaceProfileTextureObject.AddOrUpdateProfile(SubsurfaceProfileOverrideSettings, SubsurfaceProfileOverride);
					}

					InProxy->SetSubsurfaceProfileRT({ SubsurfaceType, SubsurfaceProfileOverride });
				});
			}

			// Toon profiles
			{
				struct FEntry
				{
					UToonProfile* Profile = nullptr;
					FToonProfileStruct Settings;
					FName ParameterName;
					FGuid Guid;
				};
				TArray<FEntry> Entries;
				for (int32 It = 0, Count = EngineData.NumToonProfile_Internal(); It < Count; ++It)
				{
					FEntry& Entry = Entries.AddDefaulted_GetRef();
					const FDefaultToonProfileEntry* ToonProfileEntry = EngineData.GetToonProfileEntry_Internal(It);
					if (ToonProfileEntry && ToonProfileEntry->ToonProfile)
					{
						Entry.Profile = ToonProfileEntry->ToonProfile;
						Entry.Settings = ToonProfileEntry->ToonProfile->Settings;
						Entry.Guid = ToonProfileEntry->ToonProfile->Guid;
						Entry.ParameterName = ToonProfileEntry->ParameterName;
					}
				}

				if (Entries.Num() > 0)
				{
					const UE::Materials::FMaterialProfileType* ToonType = ToonProfile::GetMaterialProfileType();
					ENQUEUE_RENDER_COMMAND(UpdateMaterialRenderProxyToon)(
						[InProxy, Entries, ToonType](FRHICommandListImmediate& RHICmdList)
						{
							InProxy->ClearToonProfileRT();
							for (const FEntry& Entry : Entries)
							{
								if (Entry.Profile)
								{
									const uint32 AllocationId = ToonProfile::AddOrUpdateProfile(Entry.Profile, Entry.Guid, Entry.Settings);
									check(AllocationId >= 0 && AllocationId < MAX_TOON_PROFILE_COUNT);
								}
								InProxy->AddToonProfileRT({ ToonType, Entry.Profile }, Entry.ParameterName);
							}
						});
				}
			}
		}
	}

	virtual bool IsPSOShaderPreloadingEnabled() override
	{
		return ::IsPSOShaderPreloadingEnabled();
	}

	virtual void PrecachePostLoadPSOs(UMaterialInterface& Material) override
	{
		if (::IsPSOShaderPreloadingEnabled())
		{
			if (Material.IsUIMaterial() || Material.IsDeferredDecal() || Material.IsPostProcessMaterial() || Material.IsLightFunctionMaterial())
			{
				FGraphEventArray Unused;
				PreloadMaterialShaderMap(Material.GetMaterialResource(GMaxRHIShaderPlatform), Unused);
			}
		}
		else if (Material.IsDeferredDecal() || Material.IsUIMaterial() || Material.IsPostProcessMaterial() || Material.IsLightFunctionMaterial())
		{
			TArray<FMaterialPSOPrecacheRequestID> MaterialPSOPrecacheRequestIDs;
			FPSOPrecacheVertexFactoryDataList VertexFactoryDataList;
			VertexFactoryDataList.Add(FPSOPrecacheVertexFactoryData(&FLocalVertexFactory::StaticType));
			if (Material.IsDeferredDecal() && PipelineStateCache::IsPSOPrecachingEnabled())
			{
				VertexFactoryDataList.Add(FDecalSceneProxy::GetBoxPSOPrecacheVertexFactoryData());
			}
			FPSOPrecacheParams PSOPrecacheParams;
			Material.PrecachePSOs(VertexFactoryDataList, PSOPrecacheParams, EPSOPrecachePriority::High, MaterialPSOPrecacheRequestIDs);
		}
	}

	virtual void PrecacheFallbackMaterialPSOs(UMaterialInterface* MaterialInterface) override
	{
		if (!GIsRHIInitialized || (MaterialInterface == nullptr) || !UPSOPrecacheSettingsManager::GetSettings().bAllDefaultMaterialPSOs)
		{
			return;
		}

		if (!PipelineStateCache::IsPSOPrecachingEnabled() && !::IsPSOShaderPreloadingEnabled())
		{
			return;
		}

		TArray<FMaterialPSOPrecacheRequestID> MaterialPrecacheRequestIDs;

		FPSOPrecacheParams PrecachePSOParams;
		PrecachePSOParams.bDefaultMaterial = true;
		PrecachePSOParams.bRequireRTDynamicGeometryUpdate = true;
		FPSOPrecacheVertexFactoryDataList AllVertexFactoryTypes;
		for (TLinkedList<FVertexFactoryType*>::TIterator It(FVertexFactoryType::GetTypeList()); It; It.Next())
		{
			FPSOPrecacheVertexFactoryData VFData;
			VFData.VertexFactoryType = *It;
			AllVertexFactoryTypes.Add(VFData);
		}

		auto PrecachePSOsFn = [&](EComponentMobility::Type Mobility, bool bReverseCulling)
		{
			PrecachePSOParams.Mobility = Mobility;
			PrecachePSOParams.bReverseCulling = bReverseCulling;
			MaterialInterface->PrecachePSOs(AllVertexFactoryTypes, PrecachePSOParams, EPSOPrecachePriority::High, MaterialPrecacheRequestIDs);
		};

		PrecachePSOsFn(EComponentMobility::Static, false);
		PrecachePSOsFn(EComponentMobility::Movable, false);
		PrecachePSOsFn(EComponentMobility::Static, true);
		PrecachePSOsFn(EComponentMobility::Movable, true);
	}

	virtual FMaterialPSOPrecacheRequestID PrecacheMaterialPSOs(ERHIFeatureLevel::Type FeatureLevel, FMaterial* Material, const FPSOPrecacheVertexFactoryData& VertexFactoryData, const FPSOPrecacheParams& PrecachePSOParams, EPSOPrecachePriority Priority, FGraphEventArray& GraphEvents) override
	{
		FMaterialPSOPrecacheParams Params;
		Params.FeatureLevel = FeatureLevel;
		Params.Material = Material;
		Params.VertexFactoryData = VertexFactoryData;
		Params.PrecachePSOParams = PrecachePSOParams;
		return ::PrecacheMaterialPSOs(Params, Priority, GraphEvents);
	}

	virtual void ReleasePSOPrecacheData(TConstArrayView<FMaterialPSOPrecacheRequestID> RequestIDs) override
	{
		TArray<FMaterialPSOPrecacheRequestID> RequestIDsArray(RequestIDs.GetData(), RequestIDs.Num());
		::ReleasePSOPrecacheData(RequestIDsArray);
	}

	virtual void CollectPSOPrecacheData(const FMaterialShaderMap& ShaderMap, const FMaterialPSOPrecacheParams& PrecacheParams, FPSOPrecacheDataArray& OutPSOInitializers) override
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FMaterialShaderMap::CollectPSOPrecacheData);

		check(PrecacheParams.VertexFactoryData.VertexFactoryType == nullptr || PrecacheParams.VertexFactoryData.VertexFactoryType->SupportsPSOPrecaching());

#if PSO_PRECACHING_VALIDATE
		ConditionalBreakOnPSOPrecacheMaterial(*PrecacheParams.Material, INDEX_NONE);
#endif

		const FMaterialShaderMapContent* LocalContent = ShaderMap.GetContent();
		if (LocalContent == nullptr)
		{
			return;
		}

		if (!ensureMsgf(ShaderMap.GetResource() && ShaderMap.GetResource()->IsResolved(), TEXT("Shadermap resource '%s' is not resolved during PSO precaching"), PrecacheParams.Material ? *PrecacheParams.Material->GetAssetName() : TEXT("<Unknown>")))
		{
			return;
		}

		const bool bHasShaderMapForVFType = PrecacheParams.Material->IsUIMaterial() || (PrecacheParams.VertexFactoryData.VertexFactoryType && LocalContent->GetMeshShaderMap(PrecacheParams.VertexFactoryData.VertexFactoryType->GetHashedName()));
		if (!bHasShaderMapForVFType)
		{
			return;
		}

		FSceneTexturesConfigInitSettings SceneTexturesConfigInitSettings;
		SceneTexturesConfigInitSettings.FeatureLevel = PrecacheParams.FeatureLevel;

		FSceneTexturesConfig SceneTexturesConfig;
		SceneTexturesConfig.Init(SceneTexturesConfigInitSettings);

		const EShadingPath ShadingPath = GetFeatureLevelShadingPath(PrecacheParams.FeatureLevel);

		OutPSOInitializers.Reserve(32);

		for (int32 Index = 0; Index < FPSOCollectorCreateManager::GetPSOCollectorCount(ShadingPath); ++Index)
		{
			PSOCollectorCreateFunction CreateFunction = FPSOCollectorCreateManager::GetCreateFunction(ShadingPath, Index);
			if (CreateFunction)
			{
				IPSOCollector* PSOCollector = CreateFunction(PrecacheParams.FeatureLevel);
				if (PSOCollector != nullptr)
				{
#if PSO_PRECACHING_VALIDATE
					ConditionalBreakOnPSOPrecacheMaterial(*PrecacheParams.Material, Index);
#endif
					PSOCollector->CollectPSOInitializers(SceneTexturesConfig, *PrecacheParams.Material, PrecacheParams.VertexFactoryData, PrecacheParams.PrecachePSOParams, OutPSOInitializers);
					delete PSOCollector;
				}
			}
		}
	}

	virtual IMaterialOnDemandShaderProvider* GetOnDemandShaderProvider() override
	{
		return UE::MaterialOnDemandShaders::GetProvider();
	}

#if WITH_ODSC
	virtual bool IsODSCActive() override
	{
		return FODSCManager::IsODSCActive();
	}

	virtual FMaterialShaderMap* FindODSCMaterialShaderMap(const FString& MaterialName, const FMaterialShaderMapId& ShaderMapId) override
	{
		return FODSCManager::FindMaterialShaderMap(MaterialName, ShaderMapId);
	}

	virtual void RegisterODSCMaterialShaderMaps(const FString& MaterialName, TConstArrayView<FMaterialShaderMap*> ShaderMaps) override
	{
		TArray<TRefCountPtr<FMaterialShaderMap>> RefShaderMaps;
		RefShaderMaps.Reserve(ShaderMaps.Num());
		for (FMaterialShaderMap* Map : ShaderMaps)
		{
			RefShaderMaps.Add(Map);
		}
		FODSCManager::RegisterMaterialShaderMaps(MaterialName, RefShaderMaps);
	}

	virtual void UnregisterODSCMaterialName(const FMaterial* Material) override
	{
		FODSCManager::UnregisterMaterialName(Material);
	}

	virtual void RegisterODSCMaterialInstance(const UMaterialInstance* Instance) override
	{
		FODSCManager::RegisterMaterialInstance(Instance);
	}

	virtual void UnregisterODSCMaterialInstance(const UMaterialInstance* Instance) override
	{
		FODSCManager::UnregisterMaterialInstance(Instance);
	}
#endif

	virtual void RegisterCookedShaderStats(uint32 NumShaders, float CompileTime, EShaderPlatform Platform, const FString& MaterialPath, const FString& DebugDescription) override
	{
		if (GShaderCompilerStats != nullptr)
		{
			GShaderCompilerStats->RegisterCookedShaders(NumShaders, CompileTime, Platform, MaterialPath, DebugDescription);
		}
	}

#if WITH_EDITOR
	virtual void NotifyMaterialChanged(UMaterialInterface* Material) override
	{
		FObjectCacheEventSink::NotifyMaterialChanged_Concurrent(Material);
	}

	virtual void NotifyReferencedTextureChanged(UMaterialInterface* Material) override
	{
		FObjectCacheEventSink::NotifyReferencedTextureChanged_Concurrent(Material);
	}

	virtual void NotifyMaterialDestroyed(UMaterialInterface* Material) override
	{
		FObjectCacheEventSink::NotifyMaterialDestroyed_Concurrent(Material);
	}

	virtual void OnMaterialInvalidated(FMaterialRenderProxy* Proxy) override
	{
		FStaticLightingSystemInterface::OnMaterialInvalidated.Broadcast(Proxy);
	}

	virtual void QueueLateShaderMaterialRecompile(const FMaterial* Material) override
	{
		::QueueLateShaderMaterialRecompile(Material);
	}

	virtual void FinishTextureCompilation(TArrayView<UTexture*> Textures) override
	{
		FTextureCompilingManager::Get().FinishCompilation(Textures);
	}

	virtual void SubmitRemainingJobsForWorld(UWorld* World, EMaterialShaderPrecompileMode CompileMode) override
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(UMaterialInterface::SubmitRemainingJobsForWorld);

		TSet<UMaterialInterface*> MaterialsToCache;
		FObjectCacheContextScope ObjectCacheScope;

		for (IPrimitiveComponent* PrimitiveComponentInterface : ObjectCacheScope.GetContext().GetPrimitiveComponents())
		{
			if (World && PrimitiveComponentInterface->GetWorld() != World)
			{
				continue;
			}

			if (PrimitiveComponentInterface->IsRenderStateCreated())
			{
				TObjectCacheIterator<UMaterialInterface> UsedMaterials = ObjectCacheScope.GetContext().GetUsedMaterials(PrimitiveComponentInterface);
				for (UMaterialInterface* MaterialInterface : UsedMaterials)
				{
					if (MaterialInterface && !MaterialInterface->IsComplete())
					{
						MaterialsToCache.Add(MaterialInterface);
					}
				}
			}
		}

		// Add UI and PP Materials.
		for (TObjectIterator<UMaterialInterface> It(/*AdditionalExclusionFlags = */RF_ClassDefaultObject, /*InInternalExclusionFlags = */EInternalObjectFlags::Garbage); It; ++It)
		{
			UMaterial* Material = It->GetMaterial();
			if (Material &&
				(Material->IsUIMaterial() || Material->IsPostProcessMaterial()) &&
				!Material->IsComplete())
			{
				MaterialsToCache.Add(*It);
			}
		}

		if (MaterialsToCache.Num())
		{
			FMaterialUpdateContext UpdateContext(FMaterialUpdateContext::EOptions::SyncWithRenderingThread);
			for (UMaterialInterface* Material : MaterialsToCache)
			{
				UpdateContext.AddMaterialInterface(Material);
				Material->CacheShaders(CompileMode);
			}
		}
	}

	virtual bool IsRunningUserConstructionScript(const UObject& Outer) override
	{
		const AActor* OwningActor = Cast<AActor>(&Outer);
		if (!OwningActor)
		{
			OwningActor = Outer.GetTypedOuter<AActor>();
		}
		return OwningActor && OwningActor->IsRunningUserConstructionScript();
	}

	virtual void UpdateAtlasPositionScalars(TArray<FScalarParameterValue>& ScalarParameterValues) override
	{
		for (FScalarParameterValue& ScalarParam : ScalarParameterValues)
		{
			const FSoftObjectPath& AtlasPath = ScalarParam.AtlasData.Atlas.ToSoftObjectPath();
			const FSoftObjectPath& CurvePath = ScalarParam.AtlasData.Curve.ToSoftObjectPath();
			if (ScalarParam.AtlasData.bIsUsedAsAtlasPosition && !AtlasPath.IsNull() && !CurvePath.IsNull())
			{
				UE_COOK_DISABLE_PACKAGE_ACCESS_TRACKING_SCOPED();
				FCookLoadScope EditorOnlyLoadScope(ECookLoadType::EditorOnly);
				UCurveLinearColorAtlas* Atlas = Cast<UCurveLinearColorAtlas>(AtlasPath.TryLoad(nullptr, ELoadFlags(LOAD_NoWarn | LOAD_Quiet)));
				UCurveLinearColor* Curve = Atlas ? Cast<UCurveLinearColor>(CurvePath.TryLoad(nullptr, ELoadFlags(LOAD_NoWarn | LOAD_Quiet))) : nullptr;
				if (Curve && Atlas)
				{
					Curve->ConditionalPostLoad();
					Atlas->ConditionalPostLoad();
					int32 Index = INDEX_NONE;
					if (Atlas->GetCurveIndex(Curve, Index))
					{
						ScalarParam.ParameterValue = (float)Index;
					}
				}
			}
		}
	}

	virtual void RecompileMaterialWithDependents(UMaterialInterface& Material) override
	{
		FMaterialUpdateContext UpdateContext;
		UpdateContext.AddMaterialInterface(&Material);
		Material.ForceRecompileForRendering();
	}
#endif
} GEngineMaterialHost;

static struct FEngineMaterialBuildHost final : IMaterialBuildHost
{
	FEngineMaterialBuildHost()
	{
		SetMaterialBuildHost(this);
	}

	virtual bool IsMaterialMapDDCEnabled() override
	{
		return ::IsMaterialMapDDCEnabled();
	}

	virtual bool IsShaderCompilationSkipped() override
	{
		return GShaderCompilingManager && GShaderCompilingManager->IsShaderCompilationSkipped();
	}

	virtual bool AreShaderErrorsFatal() override
	{
		return ::AreShaderErrorsFatal();
	}

	virtual void FinishAllShaderCompilation() override
	{
		if (GShaderCompilingManager)
		{
			GShaderCompilingManager->FinishAllCompilation();
		}
	}

	virtual uint64 GetExternalCodeReferencesHash(const FMaterialCachedExpressionData& CachedData) override
	{
		return ComputeExternalCodeReferencesHash(CachedData);
	}

#if WITH_EDITOR
	virtual void AnalyzeMaterialCachedExpressionData(FMaterialCachedExpressionData& CachedData, UMaterial& Material, const FMaterialLayersFunctions* LayersOverrides) override
	{
		AnalyzeMaterialCachedExpressionDataImpl(CachedData, Material, LayersOverrides);
	}

	virtual void ValidateMaterialCachedExpressionData(FMaterialCachedExpressionData& CachedData, const UMaterialInterface& Material) override
	{
		ValidateMaterialCachedExpressionDataImpl(CachedData, Material);
	}

	virtual void BeginCompileMeshMaterialShader(
		const FMeshMaterialShaderType& ShaderType,
		EShaderCompileJobPriority Priority,
		uint32 ShaderMapJobId,
		int32 PermutationId,
		EShaderPlatform Platform,
		EShaderPermutationFlags PermutationFlags,
		const FMaterial* Material,
		const FMaterialCompilationOutput& CompilationOutput,
		FSharedShaderCompilerEnvironment* MaterialEnvironment,
		const FVertexFactoryType* VertexFactoryType,
		TArray<TRefCountPtr<FShaderCommonCompileJob>>& NewJobs,
		const FString& DebugGroupName,
		const TCHAR* DebugDescription,
		const TCHAR* DebugExtension) override
	{
		BeginCompileMeshMaterialShaderImpl(
			ShaderType, Priority, ShaderMapJobId, PermutationId, Platform, PermutationFlags,
			Material, CompilationOutput, MaterialEnvironment, VertexFactoryType, NewJobs,
			DebugGroupName, DebugDescription, DebugExtension);
	}

	virtual void BeginCompileMeshMaterialShaderPipeline(
		EShaderCompileJobPriority Priority,
		uint32 ShaderMapJobId,
		int32 PermutationId,
		EShaderPlatform Platform,
		EShaderPermutationFlags PermutationFlags,
		const FMaterial* Material,
		const FMaterialCompilationOutput& CompilationOutput,
		FSharedShaderCompilerEnvironment* MaterialEnvironment,
		const FVertexFactoryType* VertexFactoryType,
		const FShaderPipelineType* ShaderPipeline,
		TArray<TRefCountPtr<FShaderCommonCompileJob>>& NewJobs,
		const FString& DebugGroupName,
		const TCHAR* DebugDescription,
		const TCHAR* DebugExtension) override
	{
		BeginCompileMeshMaterialShaderPipelineImpl(
			Priority, ShaderMapJobId, PermutationId, Platform, PermutationFlags,
			Material, CompilationOutput, MaterialEnvironment, VertexFactoryType, ShaderPipeline, NewJobs,
			DebugGroupName, DebugDescription, DebugExtension);
	}

	virtual FShader* FinishCompileMeshMaterialShader(
		const FMeshMaterialShaderType& ShaderType,
		const FMaterialUniformView& Uniforms,
		uint64 MaterialShaderMapHash,
		const FShaderCompileJob& CurrentJob,
		const FShaderPipelineType* ShaderPipelineType,
		const FString& InDebugDescription) override
	{
		return FinishCompileMeshMaterialShaderImpl(ShaderType, Uniforms, MaterialShaderMapHash, CurrentJob, ShaderPipelineType, InDebugDescription);
	}

	virtual void SetupMeshMaterialShaderCompileEnvironment(
		const FMeshMaterialShaderType& ShaderType,
		EShaderPlatform Platform,
		const FMaterialShaderParameters& MaterialParameters,
		const FVertexFactoryType* VertexFactoryType,
		int32 PermutationId,
		EShaderPermutationFlags Flags,
		FShaderCompilerEnvironment& Environment) override
	{
		SetupMeshMaterialShaderCompileEnvironmentImpl(ShaderType, Platform, MaterialParameters, VertexFactoryType, PermutationId, Flags, Environment);
	}

	virtual void RegenerateMICParameterStateId(UMaterialInstanceConstant& MIC) override
	{
		MIC.GetPartial<FMaterialInstanceConstantBuildData>().ParameterStateId = FGuid::NewGuid();
	}

	virtual uint32 GetMICParameterStateIdCRC(const UMaterialInstanceConstant& MIC, uint32 CurrentCRC) override
	{
		return FCrc::TypeCrc32(MIC.GetPartial<FMaterialInstanceConstantBuildData>().ParameterStateId, CurrentCRC);
	}
#endif // WITH_EDITOR
} GEngineMaterialBuildHost;

#if WITH_EDITOR
static struct FEngineMaterialCookHost final : IMaterialCookHost
{
	FEngineMaterialCookHost()
	{
		SetMaterialCookHost(this);
	}

	virtual void IncrementMaterialCookStat() override
	{
		if (GShaderCompilerStats)
		{
			GShaderCompilerStats->IncrementMaterialCook();
		}
	}
} GEngineMaterialCookHost;
#endif

} // namespace UE::Materials::Private

bool UMaterialParameterCollection::IsInstanceOf(const FGuid& CollectionStateId) const
{
	for (const UMaterialParameterCollection* BaseCollection = this; BaseCollection; BaseCollection = BaseCollection->Base)
	{
		if (BaseCollection->StateId == CollectionStateId)
		{
			return true;
		}
	}

	return false;
}
