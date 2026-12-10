// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "BoneAttachmentTypes.h"
#include "InstanceDataTypes.h"
#include "PrimitiveSceneProxy.h"
#include "RenderUtils.h"
#include "SkeletalMeshTypes.h"
#include "SkeletalRenderPublic.h"
#include "SkinningSceneExtensionInterface.h"
#include "MeshComponentDebugRenderingDefines.h"

#include <atomic>

#if ENABLE_MESH_COMPONENT_DEBUG_RENDERING
#include "Engine/EngineTypes.h"      // ECollisionTraceFlag
#include "Engine/CollisionProfile.h" // FCollisionResponseContainer
#endif

/*-----------------------------------------------------------------------------
FSkeletalMeshSceneProxy
-----------------------------------------------------------------------------*/

class FSkeletalMeshObject;
class FSkinningSceneExtensionProxy;
class IMaterial;

struct FSkinnedMeshSceneProxyDesc;
struct FSkelMeshRenderSection;

/** How the instances of an instanced skinned mesh select their LOD. */
enum class EInstanceLODSelection : uint8
{
	/** The mesh object's LOD. */
	None,

	/** Instance culling selects each instance's LOD from screen size bands. */
	ScreenSize,

	/** The skinning cache selects each instance's LOD: draws cover every LOD, without screen size bands. */
	Override,
};

/**
 * A skeletal mesh component scene proxy.
 */
class FSkeletalMeshSceneProxy
	: public FPrimitiveSceneProxy
{
public:
	ENGINE_API SIZE_T GetTypeHash() const override;

	/** 
	 * Constructor. 
	 * @param	Component - skeletal mesh primitive being added
	 */
	ENGINE_API FSkeletalMeshSceneProxy(const USkinnedMeshComponent* Component, FSkeletalMeshRenderData* InSkelMeshRenderData);
	ENGINE_API FSkeletalMeshSceneProxy(const FSkinnedMeshSceneProxyDesc& InMeshDesc, FSkeletalMeshRenderData* InSkelMeshRenderData);

	UE_DEPRECATED(5.8, "MeshDesc now has MinLODLevel and InClampedLODIndex is unused")
	ENGINE_API FSkeletalMeshSceneProxy(const FSkinnedMeshSceneProxyDesc& InMeshDesc, FSkeletalMeshRenderData* InSkelMeshRenderData, int32 InClampedLODIndex);

	ENGINE_API virtual ~FSkeletalMeshSceneProxy();

#if WITH_EDITOR
	ENGINE_API virtual HHitProxy* CreateHitProxies(UPrimitiveComponent* Component, TArray<TRefCountPtr<HHitProxy> >& OutHitProxies) override;
#endif
	ENGINE_API virtual void DrawStaticElements(FStaticPrimitiveDrawInterface* PDI) override;
	ENGINE_API virtual void GetDynamicMeshElements(const TArray<const FSceneView*>& Views, const FSceneViewFamily& ViewFamily, uint32 VisibilityMap, FMeshElementCollector& Collector) const override;

	ENGINE_API virtual const FCardRepresentationData* GetMeshCardRepresentation() const override;

	ENGINE_API virtual void CreateRenderThreadResources(FRHICommandListBase& RHICmdList) override;
	ENGINE_API virtual void DestroyRenderThreadResources() override;

#if RHI_RAYTRACING
	ENGINE_API virtual bool HasRayTracingRepresentation() const override;

	virtual bool IsRayTracingRelevant() const override { return true; }

	virtual bool IsRayTracingStaticRelevant() const override
	{
		return bRayTraceStatic;
	}

	ENGINE_API virtual ERayTracingPrimitiveFlags GetRayTracingPrimitiveFlags() override;

	ENGINE_API virtual RayTracing::FGeometryGroupHandle GetRayTracingGeometryGroupHandle() const override;

	ENGINE_API virtual TArray<FRayTracingGeometry*> GetStaticRayTracingGeometries() const override;
	ENGINE_API virtual void GetStaticRayTracingInstances(FStaticRayTracingInstances& OutRayTracingInstances) override;

	ENGINE_API virtual void GetDynamicRayTracingInstances(FRayTracingInstanceCollector& Collector) override;
#endif // RHI_RAYTRACING

	ENGINE_API virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* View) const override;
	ENGINE_API virtual bool CanBeOccluded() const override;
	ENGINE_API virtual bool IsUsingDistanceCullFade() const override;
	
	ENGINE_API virtual bool HasDynamicIndirectShadowCasterRepresentation() const override;
	ENGINE_API virtual void GetShadowShapes(FVector PreViewTranslation, TArray<FCapsuleShape3f>& OutCapsuleShapes) const override;

	virtual bool CanApplyStreamableRenderAssetScaleFactor() const override { return true; }

	ENGINE_API virtual void GetStreamableRenderAssetInfo(const FBoxSphereBounds& InPrimitiveBounds, TArray<FStreamingRenderAssetPrimitiveInfo>& OutStreamableRenderAssets) const override;

	ENGINE_API virtual void SetForceStreamedLOD(int32 InForceStreamedLOD) override;

	/** Return the bounds for the pre-skinned primitive in local space */
	virtual void GetPreSkinnedLocalBounds(FBoxSphereBounds& OutBounds) const override { OutBounds = PreSkinnedLocalBounds; }

	/** Returns a pre-sorted list of shadow capsules's bone indicies */
	const TArray<uint16>& GetSortedShadowBoneIndices() const
	{
		return ShadowCapsuleBoneIndices;
	}

	ENGINE_API FSkinningSceneExtensionProxy* GetSkinningSceneExtensionProxy() const override;

	FSkeletalMeshObject* GetMeshObject() const
	{
		return MeshObject;
	}

	USkinnedAsset* GetSkinnedAsset() const
	{
		return SkinnedAsset;
	}

	/**
	 * Returns the world transform to use for drawing.
	 * @param OutLocalToWorld - Will contain the local-to-world transform when the function returns.
	 * @param OutWorldToLocal - Will contain the world-to-local transform when the function returns.
	 * 
	 * @return true if out matrices are valid 
	 */
	ENGINE_API bool GetWorldMatrices( FMatrix& OutLocalToWorld, FMatrix& OutWorldToLocal ) const;

	/** Util for getting LOD index currently used by this SceneProxy. */
	ENGINE_API int32 GetCurrentLODIndex();

	UE_DEPRECATED(5.9, "Collision physics asset debug rendering now runs automatically inside the proxy's collision view path (see UE::MeshComponentDebugRender::DrawSkinnedMeshCollision); this hook is no longer invoked.")
	ENGINE_API virtual void DebugDrawPhysicsAsset(int32 ViewIndex, FMeshElementCollector& Collector, const FEngineShowFlags& EngineShowFlags) const final;

	/** Render the bones of the skeleton for debug display */
	ENGINE_API void DebugDrawSkeleton(int32 ViewIndex, FMeshElementCollector& Collector, const FEngineShowFlags& EngineShowFlags) const;

#if WITH_EDITOR
	ENGINE_API void DebugDrawPoseWatchSkeletons(int32 ViewIndex, FMeshElementCollector& Collector, const FEngineShowFlags& EngineShowFlags) const;
#endif

	virtual uint32 GetMemoryFootprint( void ) const override { return( sizeof( *this ) + GetAllocatedSize() ); }
	SIZE_T GetAllocatedSize( void ) const { return( FPrimitiveSceneProxy::GetAllocatedSize() + LODSections.GetAllocatedSize() + MaterialsPendingMorphCheck_GameThread.GetAllocatedSize() ); }

	/** Replaces the material of sections the active morph targets reach with the default material when it lacks morph target usage. Each material is checked once. */
	ENGINE_API void UpdateMorphMaterialUsage_GameThread(const FMorphTargetWeightMap& ActiveMorphTargets);


#if WITH_EDITORONLY_DATA
	ENGINE_API virtual bool GetPrimitiveDistance(int32 LODIndex, int32 SectionIndex, const FVector& ViewOrigin, float& PrimitiveDistance) const override;
	ENGINE_API virtual bool GetMeshUVDensities(int32 LODIndex, int32 SectionIndex, FVector4& WorldUVDensities) const override;
	ENGINE_API virtual bool GetMaterialTextureScales(int32 LODIndex, int32 SectionIndex, const FMaterialRenderProxy* MaterialRenderProxy, FVector4f* OneOverScales, FIntVector4* UVChannelIndices) const override;
#endif

	friend class FSkeletalMeshSectionIter;

	ENGINE_API virtual void OnTransformChanged(FRHICommandListBase& RHICmdList) override;

	ENGINE_API virtual bool GetInstanceWorldPositionOffsetDisableDistance(float& OutWPODisableDistance) const override;
	ENGINE_API virtual void SetWorldPositionOffsetDisableDistance_GameThread(int32 NewValue) override;

	virtual uint8 GetCurrentFirstLODIdx_RenderThread() const override
	{
		return GetCurrentFirstLODIdx_Internal();
	}

#if !UE_BUILD_SHIPPING
	ENGINE_API virtual uint8 GetStreamingLODWantedDeficit() const override;
#endif

	ENGINE_API virtual FDesiredLODLevel GetDesiredLODLevel_RenderThread(const FSceneView* View) const override;

	ENGINE_API bool GetCachedGeometry(FRDGBuilder& GraphBuilder, struct FCachedGeometry& OutCachedGeometry) const;

	UE_DEPRECATED(5.6, "GetCachedGeometry now requires a GraphBuilder.")
	bool GetCachedGeometry(struct FCachedGeometry& OutCachedGeometry) const { return false; }

protected:
	AActor* Owner;
	FSkeletalMeshObject* MeshObject;
	USkinnedAsset* SkinnedAsset;
	TUniquePtr<FSkinningSceneExtensionProxy> SceneExtensionProxy;
	FSkeletalMeshRenderData* RenderData;
	int32 MinLODLevel;
	// Written by SetForceStreamedLOD (any thread) while proxy gathers read it from GT / parallel-GT / worker threads
	std::atomic<int32> ForceStreamedLOD;
	uint8 NumLODs = 1u;

#if ENABLE_MESH_COMPONENT_DEBUG_RENDERING
	UE::MeshComponentDebugRender::FSkinnedMeshDebugCollisionDataPtr DebugDrawCollisionData;
	ECollisionTraceFlag DebugCollisionTraceFlag = CTF_UseSimpleAsComplex;
	FCollisionResponseContainer DebugCollisionResponseToChannels;
#endif

#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
	UE_DEPRECATED(5.9, "PhysicsAssetForDebug will be removed in a future update. Collision debug draw data now lives in DebugDrawCollisionData.")
	class UPhysicsAsset* PhysicsAssetForDebug = nullptr;
#endif

	IMaterial* OverlayMaterial;
	float OverlayMaterialMaxDrawDistance;
	float WPODisableDistance = 0.f;
	TArray<TObjectPtr<UMaterialInterface>> MaterialSlotsOverlayMaterial;

public:
#if RHI_RAYTRACING
	bool bAnySegmentUsesWorldPositionOffset : 1;
#endif

protected:
	/** data copied for rendering */
	uint8 bForceWireframe : 1;
	uint8 bIsCPUSkinned : 1;
	uint8 bCanHighlightSelectedSections : 1;
	uint8 bRenderStatic:1;
	uint8 bRenderShadowStatic : 1;
#if RHI_RAYTRACING
	uint8 bHasRayTracingRepresentation : 1;
	uint8 bRayTraceStatic : 1;
	uint8 bUseRayTracingCache : 1 = false;
#endif
#if ENABLE_MESH_COMPONENT_DEBUG_RENDERING
	uint8 bDrawDebugSkeleton:1;
#endif
	uint8 bAllowDynamicMeshBounds:1;
#if WITH_EDITOR
	uint8 bPreferTrianglesForWireframe:1;
	
	bool bHasSelectedInstances = false;
#else
	static const bool bHasSelectedInstances = false;
#endif
	EInstanceLODSelection InstanceLODSelection = EInstanceLODSelection::None;
	TEnumAsByte<ERHIFeatureLevel::Type> FeatureLevel;

	FMaterialRelevance MaterialRelevance;


	/** info for section element in an LOD */
	struct FSectionElementInfo
	{
		FSectionElementInfo(IMaterial* InMaterial, bool bInEnableShadowCasting, int32 InUseMaterialIndex, IMaterial* InPerSectionOverlayMaterial)
		: Material( InMaterial )
		, StreamingMaterial( InMaterial )
		, bEnableShadowCasting( bInEnableShadowCasting )
		, UseMaterialIndex( InUseMaterialIndex )
		, PerSectionOverlayMaterial(InPerSectionOverlayMaterial)
		{}
		
		IMaterial* Material;

		/** Material as constructed, never rewritten: the streaming gather reads it from any thread while the render thread may swap Material. */
		IMaterial* StreamingMaterial;
		
		/** Whether shadow casting is enabled for this section. */
		bool bEnableShadowCasting;
		
		/** Index into the materials array of the skel mesh or the component after LOD mapping */
		int32 UseMaterialIndex;

#if WITH_EDITOR
		/** The editor needs to be able to individual sub-mesh hit detection, so we store a hit proxy id on each mesh. */
		FHitProxyId HitProxyId;
#endif

		IMaterial* PerSectionOverlayMaterial;
	};

	/** Section elements for a particular LOD */
	struct FLODSectionElements
	{
		TArray<FSectionElementInfo> SectionElements;
	};
	
	/** Array of section elements for each LOD */
	TArray<FLODSectionElements> LODSections;

	/** 
	 * BoneIndex->capsule pairs used for rendering sphere/capsule shadows 
	 * Note that these are in refpose component space, NOT bone space.
	 */
	TArray<TPair<int32, FCapsuleShape>> ShadowCapsuleData;
	TArray<uint16> ShadowCapsuleBoneIndices;

	TSet<IMaterial*> MaterialsPendingMorphCheck_GameThread;
	
	/** The primitive's pre-skinned local space bounds. */
	FBoxSphereBounds PreSkinnedLocalBounds;

	/** Lumen cards data */
	class FCardRepresentationData* CardRepresentationData = nullptr;

#if ENABLE_MESH_COMPONENT_DEBUG_RENDERING
	/** The color we draw this component in if drawing debug bones */
	TOptional<FLinearColor> DebugDrawColor;
#endif

	/** The component streaming distance multiplier. Scales GetStreamableRenderAssetInfo's texture
	 *  texel factors and feeds the editor streaming-accuracy viewmodes. */
	float StreamingDistanceMultiplier = 1.0f;

	/** Adds the textures Material samples at the UV density of UseMaterialIndex, scaled by StreamingDistanceMultiplier. */
	ENGINE_API void GetMaterialStreamableRenderAssetInfo(const IMaterial& Material, int32 UseMaterialIndex, const FBoxSphereBounds& InPrimitiveBounds, EMaterialQualityLevel::Type QualityLevel, TArray<FStreamingRenderAssetPrimitiveInfo>& OutStreamableRenderAssets) const;

	ENGINE_API void GetDynamicElementsSection(const TArray<const FSceneView*>& Views, const FSceneViewFamily& ViewFamily, uint32 VisibilityMap,
									const FSkeletalMeshLODRenderData& LODData, const int32 LODIndex, const int32 SectionIndex, bool bSectionSelected,
								   const FSectionElementInfo& SectionElementInfo, bool bInSelectable, FMeshElementCollector& Collector) const;

	enum class EMeshElements : uint8
	{
		SectionsAndDebug,
		DebugOnly,
	};

	ENGINE_API void GetMeshElementsConditionallySelectable(const TArray<const FSceneView*>& Views, const FSceneViewFamily& ViewFamily, bool bInSelectable, uint32 VisibilityMap, FMeshElementCollector& Collector, EMeshElements Elements = EMeshElements::SectionsAndDebug) const;

	/** Only call on render thread timeline */
	ENGINE_API uint8 GetCurrentFirstLODIdx_Internal() const;

	ENGINE_API void UpdateLumenCardsFromBounds();

	ENGINE_API void DebugDrawStaticShadowIndicators(int32 ViewIndex, FMeshElementCollector& Collector, const FEngineShowFlags& EngineShowFlags) const;

#if RHI_RAYTRACING
	/**
	 * Mesh batches for every visible section of the LOD, using the ray tracing vertex factory. Overlay batches follow their
	 * section when requested; dynamic instances must not include them since they exceed the geometry's segment count.
	 * Outputs nothing for LODs outside [MinLODLevel, NumLODs). Callers are responsible for LOD residency.
	 */
	ENGINE_API void GetRayTracingMeshBatches(int32 LODIndex, bool bIncludeOverlays, TArray<FMeshBatch>& OutMeshBatches) const;

	/** Instances of the skinning cache's ray traced slots, and the static pose geometry for instances of slots it does not ray trace. */
	void GetSkinningCacheRayTracingInstances(FRayTracingInstanceCollector& Collector);
#endif

private:
	ENGINE_API void CreateBaseMeshBatch(
		const FSceneView* View, 
		const FSkeletalMeshLODRenderData& LODData, 
		const int32 LODIndex, 
		const int32 SectionIndex, 
		const FSectionElementInfo& SectionElementInfo,
		const bool bWantWireframe,
		FMeshBatch& Mesh, 
		ESkinVertexFactoryMode VFMode = ESkinVertexFactoryMode::Default
		) const;
	
	ENGINE_API void GetStaticMeshBatch(
		const FSkeletalMeshLODRenderData& LODData,
		const int32 LODIndex,
		const FSkelMeshRenderSection& Section,
		const int32 SectionIndex,
		const FSectionElementInfo& SectionElementInfo,
		const FVertexFactory* VertexFactory,
		ESceneDepthPriorityGroup PrimitiveDPG,
		FMeshBatch& OutMeshBatch) const;

	ENGINE_API bool GetStaticShadowMeshBatch(int32 LODIndex, FMeshBatch& BaseMeshBatch, FMeshBatch& OutMeshBatch) const;

	ENGINE_API void GetOverlayMeshBatch(const FSkeletalMeshLODRenderData& LODData, IMaterial* SectionOverlayMaterial, const FMeshBatch& MeshBatch, FMeshBatch& OutOverlayMeshBatch) const;

public:
#if WITH_EDITORONLY_DATA
	struct FPoseWatchDynamicData* PoseWatchDynamicData;
#endif
};
