// Copyright Epic Games, Inc. All Rights Reserved.

#include "InstancedSkeletalMeshObject.h"
#include "Animation/TransformProviderData.h"
#include "GPUSkinCache.h"
#include "InstanceLODOverrideDefinitions.h"
#include "SkinningCacheDefinitions.h"
#include "SkeletalRenderGPUSkin.h"
#include "SceneInterface.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Rendering/RenderCommandPipes.h"
#include "ComponentRecreateRenderStateContext.h"
#include "Engine/Engine.h"

extern void InitGPUSkinVertexFactoryComponents(
	FGPUSkinDataType* VertexFactoryData,
	const FSkeletalMeshObjectGPUSkin::FVertexFactoryBuffers& VertexBuffers,
	FGPUBaseSkinVertexFactory* VertexFactory);

static void RecreateRenderStates(IConsoleVariable*)
{
	FGlobalComponentRecreateRenderStateContext Context;
}

static int32 GSkinningRasterCacheDefaultBehavior = 0;
static FAutoConsoleVariableRef CVarSkinningRasterCacheDefaultBehavior(
	TEXT("r.Skinning.Cache.Raster.DefaultBehavior"),
	GSkinningRasterCacheDefaultBehavior,
	TEXT("What instanced skinned mesh components with Skin Cache Usage 'Auto' do when inline skinning shaders are compiled.\n")
	TEXT(" 0: Exclusive, they skin inline (default)\n")
	TEXT(" 1: Inclusive, they use the skinning cache"),
	FConsoleVariableDelegate::CreateStatic(&RecreateRenderStates),
	ECVF_Default
);

#if !UE_BUILD_SHIPPING
static int32 GSkinningRasterCacheDebugRequire = 0;
static FAutoConsoleVariableRef CVarSkinningRasterCacheDebugRequire(
	TEXT("r.Skinning.Cache.Raster.DebugRequire"),
	GSkinningRasterCacheDebugRequire,
	TEXT("Treats every instanced skinned mesh as if inline skinning shaders were not compiled (mandatory cache, reference pose over budget)."),
	FConsoleVariableDelegate::CreateStatic(&RecreateRenderStates),
	ECVF_Default
);
#endif

// The renderer's raster skinning cache and instance LOD tracking (r.Skinning.Cache.Raster, r.Skinning.InstanceLOD).
static bool IsInstanceLODActive()
{
	static const IConsoleVariable* InstanceLOD = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Skinning.InstanceLOD"));
	return InstanceLOD && InstanceLOD->GetInt() != 0;
}

static bool IsSkinningRasterCacheActive()
{
	static const IConsoleVariable* RasterCache = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Skinning.Cache.Raster"));
	return RasterCache && RasterCache->GetInt() != 0 && IsInstanceLODActive();
}

bool IsInstancedSkinningCacheSupported(EShaderPlatform Platform)
{
	/**
	 * @todo: Replace the Nintendo check with a platform capability for the 16 storage buffer (SSBO) slot limit.
	 * The instance LOD override bindings push some BuildInstanceDrawCommands permutations past that limit.
	 */
	return IsGPUSkinCacheAvailable(Platform)
		&& IsGPUSkinPassThroughSupported(Platform)
		&& IsFeatureLevelSupported(Platform, ERHIFeatureLevel::SM5)
		&& !FDataDrivenShaderPlatformInfo::GetIsLanguageNintendo(Platform);
}

bool AreInstancedSkinningCacheShadersRequired(EShaderPlatform Platform)
{
	return !AreInlineSkinningShadersEnabled(Platform) && IsInstancedSkinningCacheSupported(Platform);
}

bool FInstancedSkeletalMeshObject::MayDrawFromSkinningCache(ESkinCacheUsage Usage, EShaderPlatform ShaderPlatform)
{
	const bool bUsesCache = (Usage == ESkinCacheUsage::Enabled) || (Usage != ESkinCacheUsage::Disabled && GSkinningRasterCacheDefaultBehavior != 0);
	return AreInstancedSkinningCacheShadersRequired(ShaderPlatform) || (IsInstancedSkinningCacheSupported(ShaderPlatform) && bUsesCache);
}

void FInstancedSkeletalMeshObject::InitSkinningCacheState(const FInstancedSkinnedMeshSceneProxyDesc& InMeshDesc, ERHIFeatureLevel::Type InFeatureLevel)
{
	const EShaderPlatform ShaderPlatform = GetFeatureLevelShaderPlatform(InFeatureLevel);
	const FSkeletalMeshRenderData& RenderData = GetSkeletalMeshRenderData();
	const bool bIsGPUSkin = (Type == EType::GPUSkin);

	bool bCacheCanServe = bIsGPUSkin
		&& IsGPUSkinSceneExtensionEnabled()
		&& uint32(RenderData.LODRenderData.Num()) <= INSTANCE_LOD_OVERRIDE_MAX_LODS
		&& RenderData.HasUnifiedBoneMap()
		&& !(TransformProvider && TransformProvider->UsesSkeletonBatching());

	const uint64 MaxDispatchVertices = uint64(GRHIMaxDispatchThreadGroupsPerDimension.X) * SKINNING_CACHE_THREAD_GROUP_SIZE;
	for (const FSkeletalMeshLODRenderData& LODData : RenderData.LODRenderData)
	{
		bCacheCanServe &= uint64(LODData.GetNumVertices()) * SKINNING_CACHE_VERTEX_BYTES <= SKINNING_CACHE_VF_MAX_PREVIOUS_POSITIONS_OFFSET;
		bCacheCanServe &= uint64(LODData.GetNumVertices()) <= MaxDispatchVertices;
	}

	// The mode: mandatory without inline skinning shaders (or with the debug override), else the component's usage.
	ESkinningCacheMode Mode = ESkinningCacheMode::Disabled;
	if (bCacheCanServe)
	{
#if !UE_BUILD_SHIPPING
		const bool bDebugRequired = (GSkinningRasterCacheDebugRequire != 0) && IsInstancedSkinningCacheSupported(ShaderPlatform);
#else
		const bool bDebugRequired = false;
#endif
		if (bDebugRequired || AreInstancedSkinningCacheShadersRequired(ShaderPlatform))
		{
			Mode = ESkinningCacheMode::Required;
		}
		else if (MayDrawFromSkinningCache(InMeshDesc.InstancedSkinCacheUsage, ShaderPlatform))
		{
			Mode = ESkinningCacheMode::Allowed;
		}
	}
	else if (bIsGPUSkin && AreInstancedSkinningCacheShadersRequired(ShaderPlatform))
	{
		static FCriticalSection WarnedAssetsLock;
		static TSet<FName> WarnedAssets;

		const FName AssetName = InMeshDesc.SkinnedAsset ? FName(*InMeshDesc.SkinnedAsset->GetPathName()) : NAME_None;
		bool bAlreadyWarned = false;
		{
			FScopeLock Lock(&WarnedAssetsLock);
			WarnedAssets.Add(AssetName, &bAlreadyWarned);
		}

		if (!bAlreadyWarned)
		{
			UE_LOGF(LogSkeletalMesh, Warning, "%ls: the instanced skinning cache cannot serve it (too many LODs or vertices, no unified bone map, or skeleton batching), and this platform has no inline skinning shaders for instanced skinned meshes.",
				*AssetName.ToString());
		}
	}

	SkinningCacheState.Mode = Mode;
	SkinningCacheState.PreviousMeshObject = InMeshDesc.PreviousMeshObject;
	SkinningCacheState.bUsesInstanceLODs = (Mode != ESkinningCacheMode::Disabled) && IsInstanceLODActive();

	// Draws start from the cache when it is active, so the common case never switches vertex factory (the cache switches over budget meshes
	// to inline). Without inline skinning shaders the cached vertex factory is the only one.
	SkinningSceneExtensionPrivateData.bUseRasterSkinningCache = (Mode == ESkinningCacheMode::Required)
		|| (Mode == ESkinningCacheMode::Allowed && IsSkinningRasterCacheActive());
}

FInstancedSkeletalMeshObject::FInstancedSkeletalMeshObject(
	const FInstancedSkinnedMeshSceneProxyDesc& InMeshDesc,
	FSkeletalMeshRenderData* InRenderData,
	ERHIFeatureLevel::Type InFeatureLevel,
	EType InType)
	: FSkeletalMeshObject(InMeshDesc, InRenderData, InFeatureLevel)
	, TransformProvider(InMeshDesc.TransformProvider)
	, Type(InType)
{
	const int32 NumLODs = InRenderData->LODRenderData.Num();
	const bool bIsGPUSkin = Type == EType::GPUSkin;

	for (int32 LODIndex = 0; LODIndex < NumLODs; ++LODIndex)
	{
		LODs.Emplace(InRenderData, LODIndex, InFeatureLevel);
	}

	bUseGpuLodSelection = NumLODs > 1 && InMeshDesc.bUseGpuLodSelection && ((bIsGPUSkin && InRenderData->HasUnifiedBoneMap()) || Type == EType::Static);
	bForceAnimateSockets = InMeshDesc.bForceAnimateSockets;

	InitSkinningCacheState(InMeshDesc, InFeatureLevel);

	BoneTransformStorageMode = (bIsGPUSkin || InRenderData->HasUnifiedBoneMap()) ? EBoneTransformStorageMode::BoneMap : EBoneTransformStorageMode::Direct;

	InitResources(InMeshDesc);

	bSupportsStaticRelevance = true;

	if (Type == EType::Nanite)
	{
		NaniteMaterials = MakeUnique<Nanite::FMaterialAudit>();
		AuditMaterials(&InMeshDesc, *NaniteMaterials, true /* Set material usage flags */);
	}
}

FInstancedSkeletalMeshObject::~FInstancedSkeletalMeshObject()
{
	delete DynamicData;
	DynamicData = nullptr;
}

void FInstancedSkeletalMeshObject::InitResources(const FSkinnedMeshSceneProxyDesc& InMeshDesc)
{
	checkf(InMeshDesc.Scene && InMeshDesc.Scene->GetSkeletalMeshUpdater(), TEXT("Scene cannot be null when creating a SkeletalMeshObject."));
	UpdateHandle = InMeshDesc.Scene->GetSkeletalMeshUpdater()->Create(this);

	for (int32 LODIndex = 0; LODIndex < LODs.Num(); ++LODIndex)
	{
		FLOD& LOD = LODs[LODIndex];

		if (LOD.RenderData->LODRenderData[LODIndex].GetNumVertices() > 0)
		{
			const FSkelMeshComponentLODInfo* InitLODInfo = nullptr;

			if (InMeshDesc.LODInfo.IsValidIndex(LODIndex))
			{
				InitLODInfo = &InMeshDesc.LODInfo[LODIndex];
			}

			LOD.InitResources(InitLODInfo, FeatureLevel, Type, BoneTransformStorageMode, InMeshDesc.bRenderShadowStatic, SkinningCacheState.Mode);
		}
	}
}

void FInstancedSkeletalMeshObject::ReleaseResources()
{
	UpdateHandle.Release();

	for (FLOD& LOD : LODs)
	{
		LOD.ReleaseResources();
	}
}

void FInstancedSkeletalMeshObject::Update(
	int32 LODIndex,
	const FSkinnedMeshSceneProxyDynamicData& InDynamicData,
	const FPrimitiveSceneProxy* InSceneProxy,
	const USkinnedAsset* InSkinnedAsset,
	const FMorphTargetWeightMap& InActiveMorphTargets,
	const TArray<float>& MorphTargetWeights,
	EPreviousBoneTransformUpdateMode PreviousBoneTransformUpdateMode,
	const FExternalMorphWeightData& InExternalMorphWeightData)
{
	FDynamicData* NewDynamicData = new FDynamicData;
	NewDynamicData->LODIndex = LODIndex;
	UpdateHandle.Update(NewDynamicData);
}

FSkinningSceneExtensionProxy* FInstancedSkeletalMeshObject::CreateSceneExtensionProxy(const USkinnedAsset* InSkinnedAsset, bool bAllowScaling) const
{
	if (Type == EType::Nanite || (Type == EType::GPUSkin && IsGPUSkinSceneExtensionEnabled()))
	{
		return new FInstancedSkinningSceneExtensionProxy(TransformProvider, this, InSkinnedAsset, bAllowScaling, bForceAnimateSockets, SkinningCacheState);
	}
	// EType::Static does not register with the skinning extension (uses FLocalVertexFactory)
	return nullptr;
}

void FInstancedSkeletalMeshObject::UpdateSceneExtensionUniformBuffers(
	FRHICommandListBase& RHICmdList,
	const FSkinningHeader& SkinningHeader,
	FRHIShaderResourceView* TransformDataBufferSRV) const
{
	if (Type == EType::GPUSkin)
	{
		check(DynamicData);

		const auto UpdateVertexFactory = [&] (int32 LODIndex)
		{
			for (const TUniquePtr<FGPUBaseSkinVertexFactory>& VertexFactory : LODs[LODIndex].VertexFactories)
			{
				if (VertexFactory)
				{
					VertexFactory->UpdateUniformBuffer(RHICmdList, &SkinningHeader, TransformDataBufferSRV);
				}
			}
		};

		if (bUseGpuLodSelection)
		{
			for (int32 LODIndex = 0; LODIndex < LODs.Num(); ++LODIndex)
			{
				UpdateVertexFactory(LODIndex);
			}
		}
		else
		{
			UpdateVertexFactory(DynamicData->LODIndex);
		}
	}
}

void FInstancedSkeletalMeshObject::GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize)
{
	CumulativeResourceSize.AddDedicatedSystemMemoryBytes(sizeof(*this));
	CumulativeResourceSize.AddDedicatedSystemMemoryBytes(LODs.GetAllocatedSize());

	for (FLOD& LOD : LODs)
	{
		LOD.GetResourceSizeEx(CumulativeResourceSize);
	}
}

const FVertexFactory* FInstancedSkeletalMeshObject::GetSkinVertexFactory(
	const FSceneView* View,
	int32 LODIndex,
	int32 ChunkIdx,
	ESkinVertexFactoryMode VFMode) const
{
	const FLOD& LOD = LODs[LODIndex];

	if (Type == EType::Static)
	{
		return &LOD.LocalVertexFactory;
	}

#if RHI_RAYTRACING
	if (VFMode == ESkinVertexFactoryMode::RayTracing)
	{
		return &LOD.LocalVertexFactory;
	}
#endif

	if (SkinningSceneExtensionPrivateData.bUseRasterSkinningCache && LOD.SkinningCacheVertexFactory)
	{
		return LOD.SkinningCacheVertexFactory.Get();
	}

	if (LOD.VertexFactories.IsValidIndex(ChunkIdx))
	{
		return LOD.VertexFactories[ChunkIdx].Get();
	}

	return nullptr;
}

const FVertexFactory* FInstancedSkeletalMeshObject::GetStaticSkinVertexFactory(int32 LODIndex, int32 ChunkIdx, ESkinVertexFactoryMode VFMode) const
{
	return GetSkinVertexFactory(nullptr, LODIndex, ChunkIdx, VFMode);
}

const FLocalVertexFactory* FInstancedSkeletalMeshObject::GetStaticShadowVertexFactory(int32 LODIndex) const
{
	if (Type == EType::GPUSkin)
	{
		const FLOD& LOD = LODs[LODIndex];
		return LOD.bRenderShadowStatic ? &LOD.LocalVertexFactory : nullptr;
	}

	return nullptr;
}

#if RHI_RAYTRACING
const FRayTracingGeometry* FInstancedSkeletalMeshObject::GetStaticRayTracingGeometry() const
{
	const int32 RayTracingLODIndex = GetRayTracingLOD();
	return &LODs[RayTracingLODIndex].RenderData->LODRenderData[RayTracingLODIndex].StaticRayTracingGeometry;
}
#endif

FInstancedSkeletalMeshObject::FLOD::FLOD(FSkeletalMeshRenderData* InRenderData, int32 InLOD, ERHIFeatureLevel::Type InFeatureLevel)
	: RenderData(InRenderData)
	, LocalVertexFactory(InFeatureLevel, "FInstancedSkeletalMeshObjectLOD")
	, LODIndex(InLOD)
{}

void FInstancedSkeletalMeshObject::FLOD::InitResources(
	const FSkelMeshComponentLODInfo* InLODInfo,
	ERHIFeatureLevel::Type InFeatureLevel,
	EType InType,
	EBoneTransformStorageMode InBoneTransformStorageMode,
	bool bInRenderShadowStatic,
	ESkinningCacheMode SkinningCacheMode)
{
	check(RenderData);
	check(RenderData->LODRenderData.IsValidIndex(LODIndex));

	FSkeletalMeshLODRenderData& LODData = RenderData->LODRenderData[LODIndex];

	FSkeletalMeshObjectGPUSkin::FVertexFactoryBuffers VertexBuffers;
	VertexBuffers.StaticVertexBuffers = &LODData.StaticVertexBuffers;
	VertexBuffers.ColorVertexBuffer = FSkeletalMeshObject::GetColorVertexBuffer(LODData, InLODInfo);
	VertexBuffers.SkinWeightVertexBuffer = FSkeletalMeshObject::GetSkinWeightVertexBuffer(LODData, InLODInfo);
	VertexBuffers.NumVertices = LODData.GetNumVertices();

#if RHI_RAYTRACING
	const bool bRayTracingEnabled = IsRayTracingEnabled() && RenderData->bSupportRayTracing;
	if (bRayTracingEnabled)
	{
		RenderData->InitStaticRayTracingGeometry(LODIndex);
		bStaticRayTracingGeometryInitialized = true;
	}
#else
	const bool bRayTracingEnabled = false;
#endif

	bRenderShadowStatic = bInRenderShadowStatic;
	bHasSkinningCacheVertexFactory = (InType == EType::GPUSkin && SkinningCacheMode != ESkinningCacheMode::Disabled);

	ENQUEUE_RENDER_COMMAND(FInstancedSkeletalMeshObjectLOD_InitResources)(UE::RenderCommandPipe::SkeletalMesh,
		[this, &LODData, VertexBuffers, bRayTracingEnabled, InFeatureLevel, InType, SkinningCacheMode](FRHICommandList& RHICmdList)
	{
		if (InType == EType::GPUSkin && SkinningCacheMode != ESkinningCacheMode::Required)
		{
			TConstArrayView<FSkelMeshRenderSection> Sections = LODData.RenderSections;
			VertexFactories.Empty(Sections.Num());
			uint32 BoneOffset = 0;

			const bool bHasUnifiedBoneMap = RenderData->HasUnifiedBoneMap();

			for (const FSkelMeshRenderSection& Section : Sections)
			{
				FGPUBaseSkinVertexFactory* VertexFactory = nullptr;

				if (Section.IsValid())
				{
					const uint32 NumBones = Section.BoneMap.Num();

					const FGPUBaseSkinVertexFactory::FInitializer Initializer
					{
						  .FeatureLevel    = InFeatureLevel
						, .NumBones        = NumBones
						, .BoneOffset      = BoneOffset
						, .NumVertices     = VertexBuffers.NumVertices
						, .BaseVertexIndex = Section.BaseVertexIndex
					};

					if (VertexBuffers.SkinWeightVertexBuffer->GetBoneInfluenceType() == GPUSkinBoneInfluenceType::DefaultBoneInfluence)
					{
						VertexFactory = new TGPUSkinVertexFactory<GPUSkinBoneInfluenceType::DefaultBoneInfluence>(Initializer);
					}
					else
					{
						VertexFactory = new TGPUSkinVertexFactory<GPUSkinBoneInfluenceType::UnlimitedBoneInfluence>(Initializer);
					}

					VertexFactory->GetShaderData().UpdatedFrameNumber = ~0u;

					FGPUSkinDataType Data;
					InitGPUSkinVertexFactoryComponents(&Data, VertexBuffers, VertexFactory);
					VertexFactory->SetData(RHICmdList, &Data);
					VertexFactory->InitResource(RHICmdList);

					BoneOffset += bHasUnifiedBoneMap ? 0 : Section.BoneMap.Num();
				}

				VertexFactories.Emplace(VertexFactory);
			}
		}

		// Initialize LocalVertexFactory for Static mode (all rendering) and for ray tracing in other modes
		if (InType == EType::Static
			|| (InType == EType::GPUSkin && bRenderShadowStatic)
#if RHI_RAYTRACING
			|| bRayTracingEnabled
#endif
		)
		{
			FPositionVertexBuffer* PositionVertexBufferPtr = &LODData.StaticVertexBuffers.PositionVertexBuffer;
			FStaticMeshVertexBuffer* StaticMeshVertexBufferPtr = &LODData.StaticVertexBuffers.StaticMeshVertexBuffer;

			FLocalVertexFactory::FDataType Data;
			PositionVertexBufferPtr->BindPositionVertexBuffer(&LocalVertexFactory, Data);
			StaticMeshVertexBufferPtr->BindTangentVertexBuffer(&LocalVertexFactory, Data);
			StaticMeshVertexBufferPtr->BindPackedTexCoordVertexBuffer(&LocalVertexFactory, Data);
			StaticMeshVertexBufferPtr->BindLightMapVertexBuffer(&LocalVertexFactory, Data, 0);

			LocalVertexFactory.SetData(RHICmdList, Data);
			LocalVertexFactory.InitResource(RHICmdList);
		}

		// Same streams; the vertex shader replaces positions and tangents with each instance's skinned vertices.
		if (InType == EType::GPUSkin && SkinningCacheMode != ESkinningCacheMode::Disabled)
		{
			SkinningCacheVertexFactory = MakeUnique<FSkinningCacheVertexFactory>(InFeatureLevel, "FInstancedSkeletalMeshObjectLODCached");
			FLocalVertexFactory::FDataType Data;
			LODData.StaticVertexBuffers.PositionVertexBuffer.BindPositionVertexBuffer(SkinningCacheVertexFactory.Get(), Data);
			LODData.StaticVertexBuffers.StaticMeshVertexBuffer.BindTangentVertexBuffer(SkinningCacheVertexFactory.Get(), Data);
			LODData.StaticVertexBuffers.StaticMeshVertexBuffer.BindPackedTexCoordVertexBuffer(SkinningCacheVertexFactory.Get(), Data);
			LODData.StaticVertexBuffers.StaticMeshVertexBuffer.BindLightMapVertexBuffer(SkinningCacheVertexFactory.Get(), Data, 0);
			if (VertexBuffers.ColorVertexBuffer)
			{
				VertexBuffers.ColorVertexBuffer->BindColorVertexBuffer(SkinningCacheVertexFactory.Get(), Data);
			}
			SkinningCacheVertexFactory->SetSkinningCacheDrawLayout(LODData.GetNumVertices());
			SkinningCacheVertexFactory->SetData(RHICmdList, Data);
			SkinningCacheVertexFactory->InitResource(RHICmdList);
		}
	});
}

void FInstancedSkeletalMeshObject::FLOD::ReleaseResources()
{
	check(RenderData);

	bHasSkinningCacheVertexFactory = false;

	ENQUEUE_RENDER_COMMAND(FInstancedSkeletalMeshObjectLOD_ReleaseResources)(UE::RenderCommandPipe::SkeletalMesh,
		[this](FRHICommandList& RHICmdList)
	{
		for (auto& VertexFactory : VertexFactories)
		{
			if (VertexFactory)
			{
				VertexFactory->ReleaseResource();
			}
		}

		LocalVertexFactory.ReleaseResource();
		if (SkinningCacheVertexFactory)
		{
			SkinningCacheVertexFactory->ReleaseResource();
			SkinningCacheVertexFactory.Reset();
		}
	});

#if RHI_RAYTRACING
	if (bStaticRayTracingGeometryInitialized)
	{
		RenderData->ReleaseStaticRayTracingGeometry(LODIndex);
	}
#endif
}

//////////////////////////////////////////////////////////////////////////

class FInstancedSkeletalMeshUpdatePacket : public TSkeletalMeshUpdatePacket<FInstancedSkeletalMeshObject, FInstancedSkeletalMeshObject::FDynamicData>
{
public:
	void Add(FInstancedSkeletalMeshObject* MeshObject, FInstancedSkeletalMeshObject::FDynamicData* MeshDynamicData)
	{
		FInstancedSkeletalMeshObject::FDynamicData::Release(MeshObject->DynamicData);
		MeshObject->DynamicData = MeshDynamicData;
	}

	void Free(FInstancedSkeletalMeshObject::FDynamicData* MeshDynamicData)
	{
		FInstancedSkeletalMeshObject::FDynamicData::Release(MeshDynamicData);
	}
};

REGISTER_SKELETAL_MESH_UPDATE_BACKEND(FInstancedSkeletalMeshUpdatePacket);
