// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "SkeletalRenderPublic.h"
#include "SkeletalMeshUpdater.h"
#include "GPUSkinVertexFactory.h"
#include "SkinnedGeometryVertexFactory.h"
#include "Animation/AnimBank.h"
#include "InstancedSkinnedMeshSceneProxy.h"
#include "SkinningSceneExtensionProxy.h"

struct FSkinningHeader;

class FInstancedSkeletalMeshObject : public FSkeletalMeshObject
{
public:
	enum class EType : uint8
	{
		Nanite,
		GPUSkin,
		Static
	};

	FInstancedSkeletalMeshObject(
		const FInstancedSkinnedMeshSceneProxyDesc& InMeshDesc,
		FSkeletalMeshRenderData* InRenderData,
		ERHIFeatureLevel::Type InFeatureLevel,
		EType Type);

	~FInstancedSkeletalMeshObject();

	virtual void InitResources(const FSkinnedMeshSceneProxyDesc& InMeshDesc) override;
	virtual void ReleaseResources() override;
	virtual TArray<FTransform>* GetComponentSpaceTransforms() const override { return nullptr; }
	virtual TConstArrayView<FMatrix44f> GetReferenceToLocalMatrices() const override { return {}; }
	virtual TConstArrayView<FMatrix44f> GetPrevReferenceToLocalMatrices() const override { return {}; }
	virtual FSkinningSceneExtensionProxy* CreateSceneExtensionProxy(const USkinnedAsset* InSkinnedAsset, bool bAllowScaling) const override;
	virtual void UpdateSceneExtensionHeader(const FSkinningHeader& SkinningHeader, FRHIShaderResourceView* TransformDataBufferSRV) const override {}
	virtual void UpdateSceneExtensionUniformBuffers(FRHICommandListBase& RHICmdList, const FSkinningHeader& SkinningHeader, FRHIShaderResourceView* TransformDataBufferSRV, const FGPUSkinSceneDeformationInputs* DeformationInputs) const override;
	virtual void UpdateSkinWeightBuffer(const TArrayView<const FSkelMeshComponentLODInfo> InLODInfo) override {}
	virtual FSkinWeightVertexBufferInfo GetSkinWeightVertexBuffer_RenderThread(int32 LODIndex) const override;

	virtual const FVertexFactory* GetSkinVertexFactory(const FSceneView* View, int32 LODIndex, int32 ChunkIdx, ESkinVertexFactoryMode VFMode) const override;
	virtual const FVertexFactory* GetStaticSkinVertexFactory(int32 LODIndex, int32 ChunkIdx, ESkinVertexFactoryMode VFMode) const override;
	virtual const FLocalVertexFactory* GetStaticShadowVertexFactory(int32 LODIndex) const override;
	virtual const FLocalVertexFactory* GetReferencePoseVertexFactory(int32 LODIndex) const override;

	virtual void GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize) override;

	virtual bool IsNaniteMesh()  const override { return Type == EType::Nanite; }
	virtual bool IsGPUSkinMesh() const override { return Type == EType::GPUSkin; }
	
#if RHI_RAYTRACING
	// TODO: Support skinning in ray tracing (currently representing with static geometry)
	virtual const FRayTracingGeometry* GetStaticRayTracingGeometry() const override;
#endif

	void Update(
		int32 LODIndex,
		const FSkinnedMeshSceneProxyDynamicData& InDynamicData,
		const FPrimitiveSceneProxy* InSceneProxy,
		const USkinnedAsset* InSkinnedAsset,
		const FMorphTargetWeightMap& InActiveMorphTargets,
		const TArray<float>& MorphTargetWeights,
		EPreviousBoneTransformUpdateMode PreviousBoneTransformUpdateMode,
		const FExternalMorphWeightData& InExternalMorphWeightData) override;

	virtual int32 GetLOD() const override
	{
		// GPU instance LOD path: all per-LOD vertex factories are live, render thread derives the LOD.
		// Otherwise only the LOD picked by UpdateLODStatus has its vertex factory built — we must
		// return that index or the renderer dereferences a null VF and crashes.
		if (bUseGpuLodSelection && SkeletalMeshRenderData)
		{
			return FMath::Max3<int32>(WorkingMinDesiredLODLevel, MinLODLevel, SkeletalMeshRenderData->CurrentFirstLODIdx);
		}
		return DynamicData ? DynamicData->LODIndex : 0;
	}

	virtual bool HaveValidDynamicData() const override
	{
		return DynamicData != nullptr;
	}

	virtual const Nanite::FMaterialAudit* GetNaniteMaterials() const override { return NaniteMaterials.Get(); }

	EType GetType() const
	{
		return Type;
	}

	const FInstancedSkinningCacheState& GetSkinningCacheState() const
	{
		return SkinningCacheState;
	}


protected:
	void InitSkinningCacheState(const FInstancedSkinnedMeshSceneProxyDesc& InMeshDesc, ERHIFeatureLevel::Type InFeatureLevel);

	class FDynamicData : public TSkeletalMeshDynamicData<FInstancedSkeletalMeshObject, FDynamicData>
	{
	};

	struct FLOD
	{
		FSkeletalMeshRenderData* RenderData;
		FSkinWeightVertexBufferInfo SkinWeights_RenderThread;
		FLocalVertexFactory	LocalVertexFactory;
		TUniquePtr<FSkinnedGeometryVertexFactory> SkinningCacheVertexFactory;
		TArray<TUniquePtr<FGPUBaseSkinVertexFactory>> VertexFactories;
		int32 LODIndex;
		bool bStaticRayTracingGeometryInitialized = false;
		bool bHasSkinningCacheVertexFactory = false;
		bool bRenderShadowStatic = false;

		FLOD(FSkeletalMeshRenderData* InRenderData, int32 InLOD, ERHIFeatureLevel::Type InFeatureLevel);

		void InitResources(
			const FSkelMeshComponentLODInfo* InLODInfo,
			ERHIFeatureLevel::Type InFeatureLevel,
			EType Type,
			EBoneTransformStorageMode InBoneTransformStorageMode,
			bool bInRenderShadowStatic,
			ESkinningCacheMode SkinningCacheMode);

		void ReleaseResources();

		void GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize)
		{
			CumulativeResourceSize.AddUnknownMemoryBytes(VertexFactories.GetAllocatedSize());
			CumulativeResourceSize.AddUnknownMemoryBytes(bHasSkinningCacheVertexFactory ? sizeof(FSkinnedGeometryVertexFactory) : 0);
		}
	};

	TObjectPtr<UTransformProviderData> TransformProvider;
	TArray<FLOD> LODs;
	TUniquePtr<Nanite::FMaterialAudit> NaniteMaterials;
	FSkeletalMeshUpdateHandle UpdateHandle;
	FDynamicData* DynamicData = nullptr;
	EType Type;
	FInstancedSkinningCacheState SkinningCacheState;
	bool bUseGpuLodSelection = false;
	bool bForceAnimateSockets = false;

	friend class FInstancedSkeletalMeshUpdatePacket;
};