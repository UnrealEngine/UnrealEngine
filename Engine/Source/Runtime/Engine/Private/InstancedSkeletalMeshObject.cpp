// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InstancedSkeletalMeshObject.h"
#include "Animation/TransformProviderData.h"
#include "GPUSkinCache.h"
#include "InstanceLODOverrideDefinitions.h"
#include "SkinningCacheDefinitions.h"
#include "SkeletalRenderGPUSkin.h"
#include "SkinningCacheEligibility.h"
#include "SceneInterface.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Rendering/RenderCommandPipes.h"
#include "ComponentRecreateRenderStateContext.h"
#include "Engine/Engine.h"

extern void InitGPUSkinVertexFactoryComponents(
	FGPUSkinDataType* VertexFactoryData,
	const FSkeletalMeshObjectGPUSkin::FVertexFactoryBuffers& VertexBuffers,
	FGPUBaseSkinVertexFactory* VertexFactory);

void FInstancedSkeletalMeshObject::InitSkinningCacheState(const FInstancedSkinnedMeshSceneProxyDesc& InMeshDesc, ERHIFeatureLevel::Type InFeatureLevel)
{
	const bool bIsStaticMesh = Type == EType::Static;

	ESkinningCacheMode Mode = ESkinningCacheMode::Disabled;
	if (Type == EType::GPUSkin)
	{
		Mode = UE::SkinningCache::GetInstancedSkinnedMeshMode(InMeshDesc, GetSkeletalMeshRenderData(), BoneTransformStorageMode, InFeatureLevel);
	}

	SkinningCacheState.Mode = Mode;
	SkinningCacheState.PreviousMeshObject = InMeshDesc.PreviousMeshObject;
	SkinningCacheState.bUsesInstanceLODs = (Mode != ESkinningCacheMode::Disabled) && UE::SkinningCache::IsInstanceLODActive();

	// Draws start from the cache when it is active, so the common case never switches vertex factory (the cache switches over budget meshes
	// to inline). Without inline skinning shaders the cached vertex factory is the only one.
	SkinningSceneExtensionPrivateData.bIsRasterCacheRequired = (Mode == ESkinningCacheMode::Required);
	SkinningSceneExtensionPrivateData.bIsRasterCacheUsed = SkinningSceneExtensionPrivateData.bIsRasterCacheRequired
		|| (Mode == ESkinningCacheMode::Allowed && UE::SkinningCache::IsRasterCacheActive());

	if (bIsStaticMesh)
	{
		SkinningSceneExtensionPrivateData.SkinningCacheEligibility = ESkinningCacheEligibility::None;
	}
	else
	{
		SkinningSceneExtensionPrivateData.SkinningCacheEligibility =
			UE::SkinningCache::GetInstancedRayTracingEligibility(InMeshDesc, GetSkeletalMeshRenderData(), BoneTransformStorageMode, InFeatureLevel);
	}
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

	BoneTransformStorageMode = (bIsGPUSkin || InRenderData->HasUnifiedBoneMap()) ? EBoneTransformStorageMode::BoneMap : EBoneTransformStorageMode::Direct;

	InitSkinningCacheState(InMeshDesc, InFeatureLevel);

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
	if (Type == EType::Nanite || Type == EType::GPUSkin)
	{
		return new FInstancedSkinningSceneExtensionProxy(TransformProvider, this, InSkinnedAsset, bAllowScaling, bForceAnimateSockets, SkinningCacheState);
	}
	// EType::Static does not register with the skinning extension (uses FLocalVertexFactory)
	return nullptr;
}

void FInstancedSkeletalMeshObject::UpdateSceneExtensionUniformBuffers(
	FRHICommandListBase& RHICmdList,
	const FSkinningHeader& SkinningHeader,
	FRHIShaderResourceView* TransformDataBufferSRV,
	const FGPUSkinSceneDeformationInputs* DeformationInputs) const
{
	if (Type == EType::GPUSkin)
	{
		check(DynamicData);

		// Draws from the cache don't read the inline vertex factories; switching to inline updates them.
		if (SkinningSceneExtensionPrivateData.bIsRasterCacheUsed)
		{
			return;
		}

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

		// Instances that select their own LOD draw every LOD.
		const bool bDrawsEveryLOD = bUseGpuLodSelection || SkinningCacheState.bUsesInstanceLODs;
		if (bDrawsEveryLOD)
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

	if (SkinningSceneExtensionPrivateData.bIsRasterCacheUsed && LOD.SkinningCacheVertexFactory)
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

const FLocalVertexFactory* FInstancedSkeletalMeshObject::GetReferencePoseVertexFactory(int32 LODIndex) const
{
	const FLOD& LOD = LODs[LODIndex];
	return LOD.LocalVertexFactory.IsInitialized() ? &LOD.LocalVertexFactory : nullptr;
}

FSkinWeightVertexBufferInfo FInstancedSkeletalMeshObject::GetSkinWeightVertexBuffer_RenderThread(int32 LODIndex) const
{
	check(LODs.IsValidIndex(LODIndex));

	return LODs[LODIndex].SkinWeights_RenderThread;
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
		SkinWeights_RenderThread = GetSkinWeightVertexBufferInfo(VertexBuffers.SkinWeightVertexBuffer);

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
			const bool bIsInstanced = true;
			SkinningCacheVertexFactory = FSkinnedGeometryVertexFactory::CreateForSkinningCache(RHICmdList, InFeatureLevel, "FInstancedSkeletalMeshObjectLODCached", LODData.StaticVertexBuffers, VertexBuffers.ColorVertexBuffer, bIsInstanced);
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
