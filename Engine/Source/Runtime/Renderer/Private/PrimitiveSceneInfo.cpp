// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	PrimitiveSceneInfo.cpp: Primitive scene info implementation.
=============================================================================*/

#include "PrimitiveSceneInfo.h"
#include "PrimitiveSceneProxy.h"
#include "Components/PrimitiveComponent.h"
#include "PrimitiveDrawingUtils.h"
#include "SceneCore.h"
#include "VelocityRendering.h"
#include "ScenePrivate.h"
#include "StaticMeshes/StaticMeshSceneExtension.h"
#include "DistanceField/DistanceFieldSceneExtension.h"
#include "ScenePrimitiveDataRenderer.h"
#include "RayTracingGeometry.h"
#include "Components/ComponentInterfaces.h"

#include "LogRenderer.h"
#include "RayTracing/RayTracingMaterialHitShaders.h"
#include "RayTracing/RayTracingInstanceMask.h"
#include "VT/RuntimeVirtualTextureSceneProxy.h"
#include "VT/VirtualTextureSystem.h"
#include "GPUScene.h"
#include "Async/ParallelFor.h"
#include "ProfilingDebugging/ExternalProfiler.h"
#include "Nanite/Nanite.h"
#include "Nanite/NaniteRayTracing.h"
#include "Nanite/NaniteShading.h"
#include "Rendering/NaniteResources.h"
#include "NaniteSceneProxy.h"
#include "Lumen/LumenSceneData.h"
#include "Lumen/LumenSceneCardCapture.h"
#include "RayTracingDefinitions.h"
#include "RenderCore.h"
#include "Materials/MaterialRenderProxy.h"
#include "StaticMeshBatch.h"
#include "PrimitiveSceneDesc.h"
#include "BasePassRendering.h" // TODO: Remove with later refactor (moving Nanite shading into its own files)
#include "InstanceDataSceneProxy.h"
#include "DecalRenderingCommon.h"
#include "RendererPrivateUtils.h"
#include "VirtualTextureEnum.h"
#include "LightingAttachmentGroupSceneExtension.h"
#include "ReflectionEnvironmentSceneExtension.h"
#include "IndirectLightingSceneExtension.h"
#include "MaterialCache/MaterialCacheMeshProcessor.h"
#include "Streaming/SimpleStreamableAssetManager.h"

#if RHI_RAYTRACING
#include "RayTracing/RayTracingSceneExtension.h"
#endif // RHI_RAYTRACING

extern int32 GGPUSceneInstanceClearList;

static int32 GRayTracingPrimitiveCacheMultithreaded = 1;
static FAutoConsoleVariableRef CVarRayTracingPrimitiveCacheMultithreaded(
	TEXT("r.RayTracing.MeshDrawCommands.CacheMultithreaded"),
	GRayTracingPrimitiveCacheMultithreaded,
	TEXT("Enable multithreading of raytracing primitive mesh command caching. 0=disabled, 1=enabled (default)"),
	ECVF_RenderThreadSafe);

FPrimitiveSceneInfo::FPrimitiveSceneInfoEvent FPrimitiveSceneInfo::OnGPUSceneInstancesAllocated;
FPrimitiveSceneInfo::FPrimitiveSceneInfoEvent FPrimitiveSceneInfo::OnGPUSceneInstancesFreed;

FPrimitiveFlagsCompact::FPrimitiveFlagsCompact(const FPrimitiveSceneProxy* Proxy)
	: bCastDynamicShadow(Proxy->CastsDynamicShadow())
	, bStaticLighting(Proxy->HasStaticLighting())
	, bCastStaticShadow(Proxy->CastsStaticShadow())
	, bIsNaniteMesh(Proxy->IsNaniteMesh())
	, bIsAlwaysVisible(Proxy->IsAlwaysVisible())
	, bAllVertexFactoriesSupportGPUScene(Proxy->AllVertexFactoriesSupportGPUScene())
	, bIsForceHidden(Proxy->IsForceHidden())
{}

struct FPrimitiveSceneInfoAdapter
{
	void CreateHitProxies()
	{
		if (PrimitiveComponentInterface)
		{
			// Support for legacy path for proxy creation, if not handled it'll internally invoke the IPrimitiveComponentInterface path
			if (UPrimitiveComponent* PrimitiveComponent =  PrimitiveComponentInterface->GetUObject<UPrimitiveComponent>())
			{
				DefaultHitProxy = SceneProxy->CreateHitProxies(PrimitiveComponent, HitProxies);
			}
			else 
			{
				// For all other implementers
				DefaultHitProxy = SceneProxy->CreateHitProxies(PrimitiveComponentInterface, HitProxies);
			}
		}
	}

	FPrimitiveSceneInfoAdapter(UPrimitiveComponent* InComponent)
	{
		SceneProxy = InComponent->SceneProxy;
		SceneData = &InComponent->SceneData;
		ComponentId = SceneData->PrimitiveSceneId;
		Component = InComponent;
		PrimitiveComponentInterface = InComponent->GetPrimitiveComponentInterface();
		PrimitiveDesc = nullptr;
		
		// This validates the UPrimitiveComponent has properly initialized its OwnerLastRenderTimePtr
		check(InComponent->SceneData.OwnerLastRenderTimePtr == FActorLastRenderTime::GetPtr(InComponent->GetOwner()));
		Mobility = InComponent->Mobility;

		const UPrimitiveComponent* SearchParentComponent = InComponent->GetLightingAttachmentRoot();

		if (SearchParentComponent && SearchParentComponent != InComponent)
		{
			LightingAttachmentComponentId = SearchParentComponent->GetPrimitiveSceneId();
		}

		// set LOD parent info if exists
		UPrimitiveComponent* LODParent = InComponent->GetLODParentPrimitive();
		if (LODParent)
		{
			LODParentComponentId = LODParent->GetPrimitiveSceneId();
		}

		if (GIsEditor)
		{
			CreateHitProxies();
		}
	}
	
	FPrimitiveSceneInfoAdapter(FPrimitiveSceneDesc* InPrimitiveSceneDesc)
	{
		check(InPrimitiveSceneDesc);

		Component = nullptr;
		PrimitiveComponentInterface = InPrimitiveSceneDesc->GetPrimitiveComponentInterface();
		SceneData = &InPrimitiveSceneDesc->GetSceneData();
		PrimitiveDesc = InPrimitiveSceneDesc;
		SceneProxy = InPrimitiveSceneDesc->GetSceneProxy();
		check(SceneProxy);
		ComponentId = InPrimitiveSceneDesc->GetPrimitiveSceneId();
		LODParentComponentId = InPrimitiveSceneDesc->GetLODParentId();
		LightingAttachmentComponentId = InPrimitiveSceneDesc->GetLightingAttachmentId();
		Mobility = InPrimitiveSceneDesc->GetMobility();
		
		if (GIsEditor && PrimitiveComponentInterface)
		{
			CreateHitProxies();
		}
	}
	
	FPrimitiveSceneProxy* SceneProxy;
	FPrimitiveComponentId ComponentId;
	FPrimitiveComponentId LODParentComponentId;
	FPrimitiveComponentId LightingAttachmentComponentId;
	EComponentMobility::Type Mobility;

	// mutable so that hit proxies can be moved to final destination
	mutable TArray<TRefCountPtr<HHitProxy>> HitProxies;
	HHitProxy* DefaultHitProxy = nullptr;

	FPrimitiveSceneInfoData* SceneData;
	UPrimitiveComponent* Component;
	IPrimitiveComponent* PrimitiveComponentInterface;
	FPrimitiveSceneDesc* PrimitiveDesc;
};

FPrimitiveSceneInfo::FPrimitiveSceneInfo(const FPrimitiveSceneInfoAdapter& InAdapter, FScene* InScene):
	Proxy(InAdapter.SceneProxy),
	PrimitiveComponentId(InAdapter.ComponentId),
	DefaultDynamicHitProxy(NULL),
	LastRenderTime(-FLT_MAX),
	LightList(NULL),
	Scene(InScene),
	NumMobileDynamicLocalLights(0),
	GpuLodInstanceRadius(0),
	PackedIndex(INDEX_NONE),
	PersistentIndex(FPersistentPrimitiveIndex{ INDEX_NONE }),
	PrimitiveComponentInterfaceForDebuggingOnly(InAdapter.PrimitiveComponentInterface),
	SceneData(InAdapter.SceneData),	
	bNeedsUniformBufferUpdate(false),
	bRegisteredLightmapVirtualTextureProducerCallback(false),
	bShouldRenderInMainPass(InAdapter.SceneProxy->ShouldRenderInMainPass()),
	bVisibleInRealTimeSkyCapture(InAdapter.SceneProxy->IsVisibleInRealTimeSkyCaptures())
#if RHI_RAYTRACING
	, bIsCachedRayTracingInstanceValid(false)
#endif
{
	check(PrimitiveComponentId.IsValid());
	check(Proxy);
	check(SceneData);

	LightingAttachmentRoot  = InAdapter.LightingAttachmentComponentId;	

	// Only create hit proxies in the Editor as that's where they are used.
	if (GIsEditor)
	{
		// Create a dynamic hit proxy for the primitive. 
		DefaultDynamicHitProxy = InAdapter.DefaultHitProxy;		
		HitProxies = MoveTemp(InAdapter.HitProxies);

		if( DefaultDynamicHitProxy )
		{
			check(HitProxies.Contains(DefaultDynamicHitProxy));
			DefaultDynamicHitProxyId = DefaultDynamicHitProxy->Id;
		}
	}
	
	LODParentComponentId = InAdapter.LODParentComponentId;

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	FMemory::Memzero(CachedReflectionCaptureProxies);
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	if (FInstanceCullingContext::IsGPUCullingEnabled())
	{
		GpuLodInstanceRadius = InAdapter.SceneProxy->GetGpuLodInstanceRadius();
	}
}

FPrimitiveSceneInfo::FPrimitiveSceneInfo(UPrimitiveComponent* InPrimitive,FScene* InScene)
	: FPrimitiveSceneInfo(FPrimitiveSceneInfoAdapter(InPrimitive), InScene)
{
}	

FPrimitiveSceneInfo::FPrimitiveSceneInfo(FPrimitiveSceneDesc* InPrimitiveSceneDesc,FScene* InScene)
	: FPrimitiveSceneInfo(FPrimitiveSceneInfoAdapter(InPrimitiveSceneDesc), InScene)
{
}

FPrimitiveSceneInfo::~FPrimitiveSceneInfo()
{
}

#if RHI_RAYTRACING
bool FPrimitiveSceneInfo::IsCachedRayTracingGeometryValid(int8 LODIndex, int32 InstanceIndex) const
{
	check(LODIndex >= 0 && LODIndex < RayTracingLODData.Num());

	const FRayTracingInstanceData& InstanceData = RayTracingLODData[LODIndex].Instances[InstanceIndex];
	const FRayTracingGeometry* CachedRayTracingGeometry = InstanceData.RayTracingGeometry;

	if (CachedRayTracingGeometry)
	{
		// TODO: Doesn't take Nanite Ray Tracing into account

		check(!CachedRayTracingGeometry->GetRequiresBuild() && !CachedRayTracingGeometry->HasPendingBuildRequest());

		return CachedRayTracingGeometry->IsValid() && !CachedRayTracingGeometry->IsEvicted();
	}

	return false;
}

void FPrimitiveSceneInfo::AllocateRayTracingSBT(FRayTracingInstanceData& InstanceData, const FRHIRayTracingGeometry* CachedRayTracingInstanceGeometryRHI, uint32 CachedRayTracingInstanceSegmentCount)
{
	check(InstanceData.SBTAllocation == nullptr);

	const FRHIRayTracingGeometry* RayTracingGeometry = nullptr;
	uint32 SegmentCount = 0;

	if (InstanceData.RayTracingGeometry != nullptr)
	{
		// If there is a valid FRayTracingGeometry, retrieve the RHI object and segment count from this object (RenderThread timeline valid)
		RayTracingGeometry = InstanceData.RayTracingGeometry->GetRHI();
		SegmentCount = InstanceData.RayTracingGeometry->GetInitializer().Segments.Num();
	}
	else
	{
		// If we have a valid cached raytracing instance geometry then use this one
		RayTracingGeometry = CachedRayTracingInstanceGeometryRHI;
		SegmentCount = CachedRayTracingInstanceSegmentCount;

		// TODO: Move this check out of the branch so it also applies when CachedRayTracingInstanceGeometryRHI == nullptr
		// Need to fix UE-309710 first
		checkf(InstanceData.NumCachedMeshCommands <= (int32)SegmentCount, TEXT("Number of cached ray tracing mesh commands (%d), should be lower or equal to number of segments (%d)."), InstanceData.NumCachedMeshCommands, (int32)SegmentCount);
	}

	if (SegmentCount > 0)
	{
		InstanceData.SBTAllocation = Scene->RayTracingSBT.AllocateStaticRange(SegmentCount, RayTracingGeometry, InstanceData.CachedMeshCommandFlags);

		if (InstanceData.SBTAllocation != nullptr)
		{
			InstanceData.SBTAllocationUniqueId = InstanceData.SBTAllocation->GetUniqueId();

			if (InstanceData.SBTAllocation->HasLayer(ERayTracingShaderBindingLayer::Base))
			{
				InstanceData.InstanceContributionToHitGroupIndexBase = InstanceData.SBTAllocation->GetInstanceContributionToHitGroupIndex(ERayTracingShaderBindingLayer::Base);
			}
			if (InstanceData.SBTAllocation->HasLayer(ERayTracingShaderBindingLayer::Decals))
			{
				InstanceData.InstanceContributionToHitGroupIndexDecal = InstanceData.SBTAllocation->GetInstanceContributionToHitGroupIndex(ERayTracingShaderBindingLayer::Decals);
			}
		}
	}
}

void FPrimitiveSceneInfo::CacheRayTracingShaderBindingData(FRayTracingInstanceData& InstanceData, const FRHIRayTracingGeometry* CachedRayTracingInstanceGeometryRHI)
{
	if (!ensure(InstanceData.CachedShaderBindingDataBase.IsEmpty()))
	{
		InstanceData.CachedShaderBindingDataBase.Empty();
	}

	if (!ensure(InstanceData.CachedShaderBindingDataDecal.IsEmpty()))
	{
		InstanceData.CachedShaderBindingDataDecal.Empty();
	}

	const FRHIRayTracingGeometry* RayTracingGeometry = nullptr;
	bool bDynamicRayTracingGeometry = false;

	if (InstanceData.RayTracingGeometry != nullptr)
	{
		RayTracingGeometry = InstanceData.RayTracingGeometry->GetRHI();
		bDynamicRayTracingGeometry = InstanceData.RayTracingGeometry->GetInitializer().bAllowUpdate;
	}
	else
	{
		// this path is only used by Nanite Ray Tracing so bDynamicRayTracingGeometry = false
		RayTracingGeometry = CachedRayTracingInstanceGeometryRHI;
	}

	if (InstanceData.SBTAllocation != nullptr)
	{
		for (int32 CachedMeshCommandIndex = 0; CachedMeshCommandIndex < InstanceData.NumCachedMeshCommands; ++CachedMeshCommandIndex)
		{
			const int32 CommandIndex = InstanceData.BaseCachedMeshCommandIndex + CachedMeshCommandIndex;
			const FRayTracingMeshCommand& MeshCommand = Scene->CachedRayTracingMeshCommands[CommandIndex];
			const ERayTracingLocalShaderBindingType BindingType = MeshCommand.bCanBeCached ? ERayTracingLocalShaderBindingType::Persistent : ERayTracingLocalShaderBindingType::Transient;

			if (InstanceData.SBTAllocation->HasLayer(ERayTracingShaderBindingLayer::Base))
			{
				const bool bHidden = MeshCommand.bDecal;
				const uint32 RecordIndex = InstanceData.SBTAllocation->GetRecordIndex(ERayTracingShaderBindingLayer::Base, MeshCommand.GeometrySegmentIndex);
				InstanceData.CachedShaderBindingDataBase.Add(FRayTracingShaderBindingData(CommandIndex, RayTracingGeometry, bDynamicRayTracingGeometry, RecordIndex, BindingType, bHidden));
			}

			if (InstanceData.SBTAllocation->HasLayer(ERayTracingShaderBindingLayer::Decals))
			{
				const bool bHidden = !MeshCommand.bDecal;
				const uint32 RecordIndex = InstanceData.SBTAllocation->GetRecordIndex(ERayTracingShaderBindingLayer::Decals, MeshCommand.GeometrySegmentIndex);
				InstanceData.CachedShaderBindingDataDecal.Add(FRayTracingShaderBindingData(CommandIndex, RayTracingGeometry, bDynamicRayTracingGeometry, RecordIndex, BindingType, bHidden));
			}
		}
	}
}

void FPrimitiveSceneInfo::CacheRayTracingInstance(FRayTracingInstanceData& InstanceData, FRayTracingGeometryInstance Instance)
{
	check(InstanceData.RayTracingInstanceIndexMain == UINT32_MAX);
	check(InstanceData.RayTracingInstanceIndexDecal == UINT32_MAX);

	const RayTracing::FGeometryHandle GeometryHandle = InstanceData.RayTracingGeometry ? InstanceData.RayTracingGeometry->GetGeometryHandle() : RayTracing::FGeometryHandle();

	const bool bIsFarFieldInstance = Proxy->IsRayTracingFarField();

	const bool bNeedMainInstance = !InstanceData.CachedMeshCommandFlags.bAllSegmentsDecal;

	// if primitive has mixed decal and non-decal segments we need to have two ray tracing instances
	// one containing non-decal segments and the other with decal segments
	// masking of segments is done using "hidden" hitgroups
	// TODO: Debug Visualization to highlight primitives using this?
	const bool bNeedDecalInstance = !bIsFarFieldInstance && InstanceData.CachedMeshCommandFlags.bAnySegmentsDecal;

	if (bNeedMainInstance)
	{
		Instance.InstanceContributionToHitGroupIndex = InstanceData.InstanceContributionToHitGroupIndexBase;
		InstanceData.RayTracingInstanceIndexMain = Scene->RayTracingScene.AddCachedInstance(Instance, bIsFarFieldInstance ? ERayTracingSceneLayer::FarField : ERayTracingSceneLayer::Base, Proxy, false, GeometryHandle).AsUint32();
	}
	else
	{
		InstanceData.RayTracingInstanceIndexMain = FRayTracingScene::INVALID_INSTANCE_HANDLE.AsUint32();
	}

	if (bNeedDecalInstance)
	{
		Instance.InstanceContributionToHitGroupIndex = InstanceData.InstanceContributionToHitGroupIndexDecal;
		InstanceData.RayTracingInstanceIndexDecal = Scene->RayTracingScene.AddCachedInstance(Instance, ERayTracingSceneLayer::Decals, Proxy, false, GeometryHandle).AsUint32();
	}
	else
	{
		InstanceData.RayTracingInstanceIndexDecal = FRayTracingScene::INVALID_INSTANCE_HANDLE.AsUint32();
	}

	bIsCachedRayTracingInstanceValid = Instance.GeometryRHI != nullptr || EnumHasAllFlags(Instance.Flags, ERayTracingInstanceFlags::NaniteRayTracing);
}
#endif


#if RHI_RAYTRACING
void FScene::RefreshCachedRayTracingData()
{
	// Get rid of all existing cached commands
	TArray<FPrimitiveSceneInfo*> AllPrimitives;
	AllPrimitives.Reserve(GetNumPrimitives());
	for (FPrimitiveSceneInfo* SceneInfo : PrimitiveData.SceneInfos.GetReadView())
	{
		SceneInfo->RemoveCachedRayTracingPrimitives();
		AllPrimitives.Add(SceneInfo);
	}

	check(CachedRayTracingMeshCommands.IsEmpty());

	// Re-cache all current primitives
	FPrimitiveSceneInfo::CacheRayTracingPrimitives(this, AllPrimitives);
}

struct FDeferredPrimitiveRayTracingInstanceData
{
	TArray<int32, TInlineAllocator<2>> CommandIndices;
	FRayTracingGeometryInstance Instance;
	uint32 SegmentCount = 0;
	bool bCacheInstance = false;
};

struct FDeferredPrimitiveRayTracingData
{
	FPrimitiveSceneInfo* SceneInfo = nullptr;
	TArray<TArray<FDeferredPrimitiveRayTracingInstanceData, TInlineAllocator<1>>, TInlineAllocator<1>> InstancesPerLOD;
};

template<class T>
class FCacheRayTracingPrimitivesContext
{
public:
	FCacheRayTracingPrimitivesContext(FScene* Scene)
		: CommandContext(Commands)
		, RayTracingMeshProcessor(&CommandContext, Scene, nullptr, Scene->CachedRayTracingMeshCommandsType)
	{ }

	FTempRayTracingMeshCommandStorage Commands;
	FCachedRayTracingMeshCommandContext<T> CommandContext;
	FRayTracingMeshProcessor RayTracingMeshProcessor;
	TArray<FDeferredPrimitiveRayTracingData> DeferredDatas;
};

template<class T>
int32 CacheRayTracingMeshBatch(
	const FMeshBatch& MeshBatch,
	const FPrimitiveSceneProxy* PrimitiveSceneProxy,
	FPrimitiveSceneInfo::FRayTracingInstanceData& InstanceData,
	T& Commands,
	FCachedRayTracingMeshCommandContext<T>& CommandContext,
	FRayTracingMeshProcessor& RayTracingMeshProcessor)
{
	// Why do we pass a full mask here when the dynamic case only uses a mask of 1?
	// Also note that the code below assumes only a single command was generated per batch (see SupportsCachingMeshDrawCommands(...))
	const uint64 BatchElementMask = ~0ull;
	RayTracingMeshProcessor.AddMeshBatch(MeshBatch, BatchElementMask, PrimitiveSceneProxy);

	int32 CommandIndex = CommandContext.CommandIndex;

	if (CommandContext.CommandIndex >= 0)
	{
		FRayTracingMeshCommand& RTMeshCommand = Commands[CommandContext.CommandIndex];

		RTMeshCommand.UpdateFlags(InstanceData.CachedMeshCommandFlags);

		// Update the hash
		uint64& Hash = InstanceData.CachedMeshCommandFlags.CachedMeshCommandHash;
	
		// We want the hash to change if either the shader or the binding contents change. This is used by the autoinstance feature.
		const FRHIShader* Shader = RTMeshCommand.MaterialShader;

		// TODO: It would be better to use 64 bits for both of these to reduce the chance of hash collisions
		//       but GetDynamicInstancingHash is currently a public function, so changing the return type would be an API change
		uint32 ShaderHash = Shader != nullptr ? GetTypeHash(Shader->GetHash()) : 0;
		uint32 ShaderBindingsHash = RTMeshCommand.ShaderBindings.GetDynamicInstancingHash();

		// Add MaterialShaderIndex to the hash because it's used to deduplicate SBT allocations
		// and the material shader index is stored in the user data of the SBT binding data (same shader hash can be moved to another material shader index value)

		// Add GeometrySegmentIndex to the hash as a positional encoding of the section that the material is assigned to (otherwise it's possible to get collisions in situations such as:
		// - Mesh A - 2 segments, segment 0 has 0 triangles (no mesh command generated), segment 1 uses material X
		// - Mesh B - 2 segments, segment 0 uses material X, segment 1 has 0 triangles (no mesh command generated)

		Hash = Murmur64({ Hash, (uint64(ShaderBindingsHash) << 32) | uint64(ShaderHash), (uint64(RTMeshCommand.MaterialShaderIndex) << 32) | uint64(RTMeshCommand.GeometrySegmentIndex) });

		CommandContext.CommandIndex = -1;
	}

	return CommandIndex;
}

template<class T>
void CacheRayTracingMeshCommands(
	TConstArrayView<FMeshBatch> MeshBatches,
	FPrimitiveSceneProxy* PrimitiveSceneProxy,
	int32 LODIndex,
	FPrimitiveSceneInfo::FRayTracingInstanceData& RayTracingInstanceData,
	FDeferredPrimitiveRayTracingInstanceData& DeferredData,
	T& Commands,
	FCachedRayTracingMeshCommandContext<T>& CommandContext,
	FRayTracingMeshProcessor& RayTracingMeshProcessor)
{
	ensureMsgf(MeshBatches.Num() > 0, TEXT("Caching ray tracing mesh commands but instance doesn't have any."));
		
	for (const FMeshBatch& Mesh : MeshBatches)
	{
		check(Mesh.LODIndex == LODIndex);
		const int32 CommandIndex = CacheRayTracingMeshBatch(Mesh, PrimitiveSceneProxy, RayTracingInstanceData, Commands, CommandContext, RayTracingMeshProcessor);

		if (CommandIndex >= 0)
		{
			DeferredData.CommandIndices.Add(CommandIndex);
		}
	}
}

void FPrimitiveSceneInfo::CacheRayTracingPrimitives(FScene* Scene, const TArrayView<FPrimitiveSceneInfo*>& SceneInfos)
{
	if (IsRayTracingEnabled(Scene->GetShaderPlatform()))
	{
		CSV_SCOPED_TIMING_STAT_EXCLUSIVE(FPrimitiveSceneInfo_CacheRayTracingPrimitives)
		SCOPED_NAMED_EVENT(FPrimitiveSceneInfo_CacheRayTracingPrimitives, FColor::Emerald);

		checkf(GRHISupportsMultithreadedShaderCreation, TEXT("Raytracing code needs the ability to create shaders from task threads."));
		
		FRayTracingMeshCommandStorage& CachedRayTracingMeshCommands = Scene->CachedRayTracingMeshCommands;

		{
			FRayTracingSceneExtension& RayTracingSceneExtension = Scene->GetExtension<FRayTracingSceneExtension>();
			const auto PrimitiveRayTracingDatas = RayTracingSceneExtension.PrimitiveRayTracingDatas.GetReadView();

			TPrimitiveIdBasedArray<ERayTracingPrimitiveFlags>& PrimitiveRayTracingFlags = RayTracingSceneExtension.PrimitiveRayTracingFlags;

			TArray<FCacheRayTracingPrimitivesContext<FTempRayTracingMeshCommandStorage>> Contexts;
			ParallelForWithTaskContext(
				Contexts,
				SceneInfos.Num(),
				[Scene](int32 ContextIndex, int32 NumContexts) { return Scene; },
				[Scene, &SceneInfos, &PrimitiveRayTracingDatas, &PrimitiveRayTracingFlags, &RayTracingSceneExtension, AccessHandle = SceneData::CaptureTaskAccess()](FCacheRayTracingPrimitivesContext<FTempRayTracingMeshCommandStorage>& Context, int32 Index)
				{
					FTaskTagScope Scope(ETaskTag::EParallelRenderingThread);
					SceneData::FTaskAccessScope AccessScope(AccessHandle);

					FPrimitiveSceneInfo* SceneInfo = SceneInfos[Index];
					FPrimitiveSceneProxy* SceneProxy = SceneInfo->Proxy;

					const int32 PrimitiveIndex = SceneInfo->GetIndex();
					const FPersistentPrimitiveIndex ScenePrimitiveId = SceneInfo->GetPersistentIndex();

					const FRayTracingSceneExtension::FPrimitiveRayTracingData& PrimitiveRayTracingData = PrimitiveRayTracingDatas[ScenePrimitiveId];

#if DO_CHECK
					{
						check(SceneInfo->GetRayTracingLODDataNum() == 0);

						Experimental::FHashElementId SceneRayTracingGroupId;
						const int32 RayTracingGroupId = SceneProxy->GetRayTracingGroupId();
						if (RayTracingGroupId != -1)
						{
							SceneRayTracingGroupId = Scene->PrimitiveRayTracingGroups.FindId(RayTracingGroupId);
						}

						check(Scene->PrimitiveRayTracingGroupIds[PrimitiveIndex] == SceneRayTracingGroupId);

						RayTracingSceneExtension.CheckPrimitiveRayTracingData(ScenePrimitiveId);
					}
#endif

					ERayTracingPrimitiveFlags& Flags = PrimitiveRayTracingFlags[ScenePrimitiveId];
					Flags = SceneProxy->GetRayTracingPrimitiveFlags();

					// the following flags cause ray tracing mesh command / instance caching to be disabled
					static const ERayTracingPrimitiveFlags DisableCacheFlags =
						ERayTracingPrimitiveFlags::Dynamic
						| ERayTracingPrimitiveFlags::Exclude
						| ERayTracingPrimitiveFlags::Skip
						| ERayTracingPrimitiveFlags::UnsupportedProxyType;

					if (!EnumHasAnyFlags(Flags, DisableCacheFlags))
					{
						check(SceneInfo->GetRayTracingLODDataNum() == 0);

						FStaticRayTracingInstances StaticRayTracingInstances;
						SceneProxy->GetStaticRayTracingInstances(StaticRayTracingInstances);

						const int32 NumLODs = StaticRayTracingInstances.LODs.Num();

						TArray<FRayTracingLODData> RayTracingLODDatas;
						RayTracingLODDatas.Reserve(NumLODs);

						FDeferredPrimitiveRayTracingData& DeferredData = Context.DeferredDatas.AddDefaulted_GetRef();
						DeferredData.SceneInfo = SceneInfo;
						DeferredData.InstancesPerLOD.SetNum(NumLODs);

						for (int32 LODIndex = 0; LODIndex < NumLODs; ++LODIndex)
						{
							const FStaticRayTracingInstancesLOD& StaticRayTracingInstancesLOD = StaticRayTracingInstances.LODs[LODIndex];
							const int32 NumInstances = StaticRayTracingInstancesLOD.Instances.Num();

							FRayTracingLODData& RayTracingLODData = RayTracingLODDatas.AddDefaulted_GetRef();
							RayTracingLODData.Instances.Reserve(NumInstances);

							DeferredData.InstancesPerLOD[LODIndex].Reserve(NumInstances);

							for (int32 InstanceIndex = 0; InstanceIndex < NumInstances; ++InstanceIndex)
							{
								const FRayTracingInstance& RayTracingInstance = StaticRayTracingInstancesLOD.Instances[InstanceIndex];

								FRayTracingInstanceData& RayTracingInstanceData = RayTracingLODData.Instances.AddDefaulted_GetRef();
								FDeferredPrimitiveRayTracingInstanceData& DeferredInstanceData = DeferredData.InstancesPerLOD[LODIndex].AddDefaulted_GetRef();

								RayTracingInstanceData.RayTracingGeometry = RayTracingInstance.Geometry;

								CacheRayTracingMeshCommands(RayTracingInstance.GetMaterials(), SceneInfo->Proxy, LODIndex, RayTracingInstanceData, DeferredInstanceData, Context.Commands, Context.CommandContext, Context.RayTracingMeshProcessor);

								if (EnumHasAnyFlags(Flags, ERayTracingPrimitiveFlags::CacheInstances))
								{
									FPrimitiveSceneInfo::SetupCachedRayTracingInstance(SceneInfo, RayTracingInstance, DeferredInstanceData.Instance, DeferredInstanceData.SegmentCount);
									DeferredInstanceData.bCacheInstance = true;
								}

								if (RayTracingInstanceData.RayTracingGeometry != nullptr)
								{
									// Checks to make sure that the primitive gets the necessary update requests when the geometry is evicted or streamed out
									checkf(!RayTracingInstanceData.RayTracingGeometry->GroupHandle.IsNull(),
										TEXT("Static ray tracing instances must use a geometry assigned to the same group as returned by GetRayTracingGeometryGroupHandle()."));
									checkf(RayTracingInstanceData.RayTracingGeometry->GroupHandle == PrimitiveRayTracingData.RayTracingGeometryGroupHandle,
										TEXT("Static ray tracing instances must use a geometry assigned to the same group as returned by GetRayTracingGeometryGroupHandle()."));
								}
							}
						}

						// Store in the Scene info
						SceneInfo->SetRayTracingLODData(MoveTemp(RayTracingLODDatas));
					}
					else
					{
						checkf(!EnumHasAnyFlags(Flags, ERayTracingPrimitiveFlags::CacheInstances), TEXT("Can't cache ray tracing instance when caching is disabled due to other flags."));
					}
				},
				GRayTracingPrimitiveCacheMultithreaded&& FApp::ShouldUseThreadingForPerformance() ? EParallelForFlags::ForceSingleThread : EParallelForFlags::None
			);

			if (Contexts.Num() > 0)
			{
				CSV_SCOPED_TIMING_STAT_EXCLUSIVE(FPrimitiveSceneInfo_CacheRayTracingPrimitives_Merge)
				SCOPED_NAMED_EVENT(FPrimitiveSceneInfo_CacheRayTracingPrimitives_Merge, FColor::Emerald);

				// copy commands generated by multiple threads to the sparse array in FScene
				// and set each mesh LOD command index
				// Also allocate the actual SBT data for each LOD
				for (const auto& Context : Contexts)
				{
					for (const FDeferredPrimitiveRayTracingData& Entry : Context.DeferredDatas)
					{
						for (int32 LODIndex = 0; LODIndex < Entry.InstancesPerLOD.Num(); ++LODIndex)
						{
							FRayTracingLODData& RayTracingLODData = Entry.SceneInfo->RayTracingLODData[LODIndex];

							for (int32 InstanceIndex = 0; InstanceIndex < Entry.InstancesPerLOD[LODIndex].Num(); ++InstanceIndex)
							{
								FRayTracingInstanceData& RayTracingInstanceData = RayTracingLODData.Instances[InstanceIndex];

								const FDeferredPrimitiveRayTracingInstanceData& DeferredInstanceData = Entry.InstancesPerLOD[LODIndex][InstanceIndex];

								const int32 NumCommands = DeferredInstanceData.CommandIndices.Num();

								const int32 StartOffset = CachedRayTracingMeshCommands.Allocate(NumCommands);

								RayTracingInstanceData.BaseCachedMeshCommandIndex = StartOffset;
								RayTracingInstanceData.NumCachedMeshCommands = NumCommands;

								// Setup the final cache mesh command indices on shared Scene CachedRayTracingMeshCommands
								for (int32 Index = 0; Index < DeferredInstanceData.CommandIndices.Num(); ++Index)
								{
									CachedRayTracingMeshCommands[StartOffset + Index] = Context.Commands[DeferredInstanceData.CommandIndices[Index]];
								}

								// Allocate SBT data now that the LOD data is fully setup
								Entry.SceneInfo->AllocateRayTracingSBT(RayTracingInstanceData, DeferredInstanceData.Instance.GeometryRHI, DeferredInstanceData.SegmentCount);

								Entry.SceneInfo->CacheRayTracingShaderBindingData(RayTracingInstanceData, DeferredInstanceData.Instance.GeometryRHI);

								if (DeferredInstanceData.bCacheInstance)
								{
									Entry.SceneInfo->CacheRayTracingInstance(RayTracingInstanceData, DeferredInstanceData.Instance);
								}
							}
						}
					}
				}
			}
		}
	}
}

void FPrimitiveSceneInfo::SetupCachedRayTracingInstance(FPrimitiveSceneInfo* SceneInfo, const FRayTracingInstance& RayTracingInstance, FRayTracingGeometryInstance& OutCachedRayTracingInstance, uint32& OutSegmentCount)
{
	checkf(RayTracingInstance.InstanceTransforms.IsEmpty() && RayTracingInstance.InstanceTransformsView.IsEmpty(),
		TEXT("Primitives with ERayTracingPrimitiveFlags::CacheInstances get instances transforms from GPUScene"));

	FPrimitiveSceneProxy* SceneProxy = SceneInfo->Proxy;

	OutCachedRayTracingInstance.NumTransforms = RayTracingInstance.NumTransforms;
	OutCachedRayTracingInstance.BaseInstanceSceneDataOffset = SceneInfo->GetInstanceSceneDataOffset();

	{
		TConstArrayView<uint32> PrimitiveInstanceIndices = RayTracingInstance.GetPrimitiveInstanceIndices();
		if (!PrimitiveInstanceIndices.IsEmpty())
		{
			checkf(RayTracingInstance.NumTransforms <= 1 && PrimitiveInstanceIndices.Num() == 1,
				TEXT("Cached static ray tracing instances currently only supports PrimitiveInstanceIndices for instances with a single transform."));
			OutCachedRayTracingInstance.BaseInstanceSceneDataOffset += PrimitiveInstanceIndices[0];
		}
	}

	if (Nanite::GetRayTracingMode() != Nanite::ERayTracingMode::Fallback && SceneProxy->IsNaniteMesh())
	{
		// nanite ray tracing geometry might not be ready yet
		// if not ready, this pointer will be patched as soon as it is

		OutCachedRayTracingInstance.GeometryRHI = Nanite::GRayTracingManager.GetRayTracingGeometry(SceneInfo);
		OutSegmentCount = Nanite::GRayTracingManager.GetRayTracingGeometrySegmentCount(SceneInfo);
	}
	else
	{
		checkf(RayTracingInstance.Geometry, TEXT("Cached ray tracing instances must have valid geometries.")); // unless using nanite ray tracing

		OutCachedRayTracingInstance.GeometryRHI = RayTracingInstance.Geometry->GetRHI();
		OutSegmentCount = RayTracingInstance.Geometry->GetInitializer().Segments.Num();
	}

	// At this point (in AddToScene()) PrimitiveIndex has been set
	check(SceneInfo->GetPersistentIndex().IsValid());
	OutCachedRayTracingInstance.DefaultUserData = SceneInfo->GetInstanceSceneDataOffset();
	OutCachedRayTracingInstance.bIncrementUserDataPerInstance = true;

	OutCachedRayTracingInstance.LightingChannelMask = SceneProxy->GetLightingChannelMask();

	OutCachedRayTracingInstance.Flags = ERayTracingInstanceFlags::None;

	FRayTracingMaskAndFlags InstanceMaskAndFlags;

	// TODO: Check CachedRayTracingInstance.bInstanceMaskAndFlagsDirty?

	if (RayTracingInstance.GetMaterials().IsEmpty())
	{
		// If the material list is empty, explicitly set the mask to 0 so it will not be added in the raytracing scene
		InstanceMaskAndFlags.Mask = 0;
	}
	else
	{
		InstanceMaskAndFlags = BuildRayTracingInstanceMaskAndFlags(RayTracingInstance, *SceneProxy);
	}

	OutCachedRayTracingInstance.Mask = InstanceMaskAndFlags.Mask;

	if (InstanceMaskAndFlags.bForceOpaque)
	{
		OutCachedRayTracingInstance.Flags |= ERayTracingInstanceFlags::ForceOpaque;
	}

	if (InstanceMaskAndFlags.bDoubleSided)
	{
		OutCachedRayTracingInstance.Flags |= ERayTracingInstanceFlags::TriangleCullDisable;
	}

	if (InstanceMaskAndFlags.bReverseCulling)
	{
		OutCachedRayTracingInstance.Flags |= ERayTracingInstanceFlags::TriangleCullReverse;
	}

	if (Nanite::GetRayTracingMode() == Nanite::ERayTracingMode::CLAS && SceneProxy->IsNaniteMesh())
	{
		OutCachedRayTracingInstance.Flags |= ERayTracingInstanceFlags::NaniteRayTracing;
	}
}

void FPrimitiveSceneInfo::SetCachedRayTracingInstanceGeometryRHI(FRHIRayTracingGeometry* GeometryRHI, uint32 SegmentCount)
{
	if (RayTracingLODData.IsEmpty())
	{
		return;
	}
	checkf(RayTracingLODData.Num() == 1, TEXT("We expect to have a single LOD when using SetCachedRayTracingInstanceGeometryRHI."));

	FRayTracingLODData& LODData = RayTracingLODData[0];

	if (LODData.Instances.IsEmpty())
	{
		return;
	}

	checkf(LODData.Instances.Num() == 1, TEXT("We expect primitive to have a single ray tracing instance when using SetCachedRayTracingInstanceGeometryRHI."));

	FRayTracingInstanceData& InstanceData = LODData.Instances[0];

	// TODO: check Nanite Ray Tracing is enabled

	if (InstanceData.SBTAllocation)
	{
		Scene->RayTracingSBT.FreeStaticRange(InstanceData.SBTAllocation);
		InstanceData.SBTAllocation = nullptr;

		InstanceData.CachedShaderBindingDataBase.Empty();
		InstanceData.CachedShaderBindingDataDecal.Empty();
	}
	
	// TODO: Could update existing SBT entries with new GeometryRHI instead of free/allocate (similar to UpdateCachedInstanceGeometry(...) below)
	AllocateRayTracingSBT(InstanceData, GeometryRHI, SegmentCount);
	CacheRayTracingShaderBindingData(InstanceData, GeometryRHI);

	if (InstanceData.RayTracingInstanceIndexMain != UINT32_MAX)
	{
		Scene->RayTracingScene.UpdateCachedInstanceGeometry(InstanceData.RayTracingInstanceIndexMain, GeometryRHI, InstanceData.InstanceContributionToHitGroupIndexBase);
	}

	if (InstanceData.RayTracingInstanceIndexDecal != UINT32_MAX)
	{
		Scene->RayTracingScene.UpdateCachedInstanceGeometry(InstanceData.RayTracingInstanceIndexDecal, GeometryRHI, InstanceData.InstanceContributionToHitGroupIndexBase);
	}

	bIsCachedRayTracingInstanceValid = GeometryRHI != nullptr || (Nanite::GetRayTracingMode() == Nanite::ERayTracingMode::CLAS && Proxy->IsNaniteMesh());
}

void FPrimitiveSceneInfo::RemoveCachedRayTracingPrimitives()
{
	if (IsRayTracingAllowed())
	{
		for (auto& LODData : RayTracingLODData)
		{
			for (auto& InstanceData : LODData.Instances)
			{
				Scene->RayTracingScene.FreeCachedInstance(InstanceData.RayTracingInstanceIndexMain);
				Scene->RayTracingScene.FreeCachedInstance(InstanceData.RayTracingInstanceIndexDecal);
				InstanceData.RayTracingInstanceIndexMain = UINT32_MAX;
				InstanceData.RayTracingInstanceIndexDecal = UINT32_MAX;

				InstanceData.CachedShaderBindingDataBase.Empty();
				InstanceData.CachedShaderBindingDataDecal.Empty();

				Scene->CachedRayTracingMeshCommands.Free(InstanceData.BaseCachedMeshCommandIndex, InstanceData.NumCachedMeshCommands);
				Scene->RayTracingSBT.FreeStaticRange(InstanceData.SBTAllocation);
			}

			LODData.Instances.Empty();
		}

		RayTracingLODData.Empty();
	}
	else
	{
		check(RayTracingLODData.IsEmpty());
	}
}
#endif

static void OnLightmapVirtualTextureDestroyed(const FVirtualTextureProducerHandle& InHandle, void* Baton)
{
	FPrimitiveSceneInfo* PrimitiveSceneInfo = static_cast<FPrimitiveSceneInfo*>(Baton);

	// Update the main uniform buffer
	PrimitiveSceneInfo->UpdateStaticLightingBuffer();

	// Also need to update lightmap data inside GPUScene
	PrimitiveSceneInfo->Scene->GPUScene.AddPrimitiveToUpdate(PrimitiveSceneInfo->GetPersistentIndex(), EPrimitiveDirtyState::ChangedStaticLighting);
}

void FPrimitiveSceneInfo::ReleaseLightmapVirtualTextureCallbacks()
{
	if (bRegisteredLightmapVirtualTextureProducerCallback)
	{
		FVirtualTextureSystem::Get().RemoveAllProducerDestroyedCallbacks(this);
		bRegisteredLightmapVirtualTextureProducerCallback = false;
	}
}

int32 FPrimitiveSceneInfo::UpdateStaticLightingBuffer()
{
	checkSlow(IsInRenderingThread());

	ReleaseLightmapVirtualTextureCallbacks();

	FPrimitiveSceneProxy::FLCIArray LCIs;
	Proxy->GetLCIs(LCIs);
	for (int32 i = 0; i < LCIs.Num(); ++i)
	{
		FLightCacheInterface* LCI = LCIs[i];

		if (LCI)
		{
			LCI->CreatePrecomputedLightingUniformBuffer_RenderingThread(Scene->GetFeatureLevel());

			// If lightmap is using virtual texture, need to set a callback to update our uniform buffers if VT is destroyed,
			// since we cache VT parameters inside these uniform buffers
			FVirtualTextureProducerHandle VTProducerHandle;
			if (LCI->GetVirtualTextureLightmapProducer(Scene->GetFeatureLevel(), VTProducerHandle))
			{
				FVirtualTextureSystem::Get().AddProducerDestroyedCallback(VTProducerHandle, &OnLightmapVirtualTextureDestroyed, this);
				bRegisteredLightmapVirtualTextureProducerCallback = true;
			}
		}
	}

	return LCIs.Num();
}

void FPrimitiveSceneInfo::AddToScene(FScene* Scene)
{
	check(IsInRenderingThread());
	SCOPED_NAMED_EVENT(FPrimitiveSceneInfo_AddToScene, FColor::Turquoise);
	
	// Temporary conversion to array of primitive scene infos.
	TArray<FPrimitiveSceneInfo*, SceneRenderingAllocator> SceneInfos;
	auto Filter = Scene->PrimitiveData.MakeFilter()
		.Dirty(Scene->PrimitiveData.PendingAddToScene);
	auto IdView = Scene->PrimitiveData.GetIdView(Filter);
	SceneInfos.Reserve(IdView.GetUpperBoundCount());
 
	for (FPersistentPrimitiveIndex Id : IdView)
	{
		SceneInfos.Add(&Scene->GetPrimitiveSceneInfoChecked(Id));
	}

	{
		SCOPED_NAMED_EVENT(FPrimitiveSceneInfo_AddToScene_UpdateBounds, FColor::Cyan);

		auto PrimitiveSceneProxies = Scene->PrimitiveData.PrimitiveSceneProxies.GetReadView();
		auto TransformsRW = Scene->PrimitiveData.Transforms.GetWriteView();
		auto PrimitiveBoundsRW = Scene->PrimitiveData.PrimitiveBounds.GetWriteView();
		auto PrimitiveFlagsCompactRW = Scene->PrimitiveData.PrimitiveFlagsCompact.GetWriteView();
		auto VisibilityIdsRW = Scene->PrimitiveData.VisibilityIds.GetWriteView();
		auto OcclusionFlagsRW = Scene->PrimitiveData.OcclusionFlags.GetWriteView();
		auto CustomOcclusionBoundsRW = Scene->PrimitiveData.CustomOcclusionBounds.GetWriteView();
		auto ComponentIdsRW = Scene->PrimitiveData.PrimitiveComponentIds.GetWriteView();
		auto PrimitiveSceneInfos = Scene->PrimitiveData.SceneInfos.GetReadView();

		for (FPersistentPrimitiveIndex ScenePrimitiveId : IdView)
		{
			FPrimitiveSceneInfo* SceneInfo = PrimitiveSceneInfos[ScenePrimitiveId];
			FPrimitiveSceneProxy* Proxy = PrimitiveSceneProxies[ScenePrimitiveId];

			TransformsRW[ScenePrimitiveId] = Proxy->GetLocalToWorld();

			// Set bounds.
			FPrimitiveBounds& PrimitiveBounds = PrimitiveBoundsRW[ScenePrimitiveId];
			FBoxSphereBounds BoxSphereBounds = Proxy->GetBounds();
			PrimitiveBounds.BoxSphereBounds = BoxSphereBounds;
			PrimitiveBounds.MinDrawDistance = Proxy->GetMinDrawDistance();
			PrimitiveBounds.MaxDrawDistance = Proxy->GetMaxDrawDistance();
			PrimitiveBounds.MaxCullDistance = PrimitiveBounds.MaxDrawDistance;

			PrimitiveFlagsCompactRW[ScenePrimitiveId] = FPrimitiveFlagsCompact(Proxy);

			// Store precomputed visibility ID.
			int32 VisibilityBitIndex = Proxy->GetVisibilityId();
			FPrimitiveVisibilityId& VisibilityId = VisibilityIdsRW[ScenePrimitiveId];
			VisibilityId.ByteIndex = VisibilityBitIndex / 8;
			VisibilityId.BitMask = (1 << (VisibilityBitIndex & 0x7));

			// Store occlusion flags.
			UpdatePrimitiveOcclusionFlags(*Scene, ScenePrimitiveId, PrimitiveSceneProxies, OcclusionFlagsRW);

			// Store occlusion bounds.
			if (Proxy->HasCustomOcclusionBounds())
			{
				CustomOcclusionBoundsRW[ScenePrimitiveId] = Proxy->GetCustomOcclusionBounds();
			}

			// Store the component.
			ComponentIdsRW[ScenePrimitiveId] = SceneInfo->PrimitiveComponentId;
			Scene->PrimitiveComponentIdToInfoMap.Add(SceneInfo->PrimitiveComponentId, SceneInfo);

#if RHI_RAYTRACING
			// Set group id
			const int32 RayTracingGroupId = SceneInfo->Proxy->GetRayTracingGroupId();
			if (RayTracingGroupId != -1)
			{
				int32 PackedIndex = SceneInfo->PackedIndex;
				Scene->PrimitiveRayTracingGroupIds[PackedIndex] = Scene->PrimitiveRayTracingGroups.FindId(RayTracingGroupId);
			}
#endif

			INC_MEMORY_STAT_BY(STAT_PrimitiveInfoMemory, sizeof(*SceneInfo) + Proxy->GetMemoryFootprint());
		}
	}


#if UE_WITH_PSO_PRECACHING
	{
		SCOPED_NAMED_EVENT(FPrimitiveSceneInfo_AddToScene_BoostAlwaysVisibleProxyPSOs, FColor::Silver);
		for (FPrimitiveSceneInfo* SceneInfo : SceneInfos)
		{
			// If proxy is always visible then boost right now, because won't go over relevance path and won't be boosted otherwise
			if (SceneInfo->Proxy->IsAlwaysVisible())
			{
				SceneInfo->Proxy->BoostPrecachedPSORequestsOnDraw();
			}
		}
	}
#endif // UE_WITH_PSO_PRECACHING
}

void FPrimitiveSceneInfo::RemoveFromScene()
{
	check(IsInRenderingThread());

	// implicit linked list. The destruction will update this "head" pointer to the next item in the list.
	while (LightList)
	{
		FLightPrimitiveInteraction::Destroy(LightList);
	}

	DEC_MEMORY_STAT_BY(STAT_PrimitiveInfoMemory, sizeof(*this) + Proxy->GetMemoryFootprint());
}

#if RHI_RAYTRACING
void FPrimitiveSceneInfo::UpdateCachedRayTracingData(FScene* Scene)
{
	FRayTracingSceneExtension* RayTracingSceneExtension = Scene->GetExtensionPtr<FRayTracingSceneExtension>();

	if (RayTracingSceneExtension == nullptr)
	{
		return;
	}

	// Temporary conversion to array of primitive scene infos.
	TArray<FPrimitiveSceneInfo*, SceneRenderingAllocator> SceneInfos;
	{
		auto Filter = Scene->PrimitiveData.MakeFilter()
			.Dirty(RayTracingSceneExtension->CachedRayTracingData)
			.Dirty(Scene->PrimitiveData.PendingAddStaticMeshes)
			.Dirty(Scene->PrimitiveData.PrimitivesNeedingStaticMeshUpdate)
			.Dirty(Scene->PrimitiveData.IsDrawnChanged)
			.Dirty(Scene->PrimitiveData.LightingChannelMask)
			.IncludeAdded();

		auto IdView = Scene->PrimitiveData.GetIdView(Filter);
		SceneInfos.Reserve(IdView.GetUpperBoundCount());

		const auto SceneInfosView = Scene->PrimitiveData.SceneInfos.GetReadView();

		for (FPersistentPrimitiveIndex Id : IdView)
		{
			if (FPrimitiveSceneInfo* SceneInfo = SceneInfosView[Id])
			{
				SceneInfo->RemoveCachedRayTracingPrimitives();

				SceneInfos.Add(SceneInfo);
			}
		}
	}

	CacheRayTracingPrimitives(Scene, SceneInfos);
}
#endif //RHI_RAYTRACING

void FPrimitiveSceneInfo::RequestStaticMeshUpdate()
{
	if (PersistentIndex.IsValid())
	{
		// Note: public entry point called from arbitrary points in the frame. Thus we must sync for each access, which is somewhat inefficient since it will always
		// perform a lookup and sync (though not terribly because we track the sync-state).
		auto NeedsUpdateRW = Scene->PrimitiveData.PrimitivesNeedingStaticMeshUpdate.GetWriteView();
		NeedsUpdateRW.MarkDirty(PersistentIndex);
	}
}

bool FPrimitiveSceneInfo::RequestUniformBufferUpdate()
{
	if (PersistentIndex.IsValid())
	{
		// Note: public entry point called from arbitrary points in the frame. Thus we must sync for each access, which is somewhat inefficient since it will always
		// perform a lookup and sync (though not terribly because we track the sync-state).
		auto UniformBufferDirtyRW = Scene->PrimitiveData.PrimitivesNeedingUniformBufferUpdate.GetWriteView();
		UniformBufferDirtyRW.MarkDirty(PersistentIndex);
		return true;
	}
	return false;
}

const FInstanceSceneDataBuffers* FPrimitiveSceneInfo::GetInstanceSceneDataBuffers() const
{ 
	if (!Scene->PrimitiveData.InstanceData.Contains(PersistentIndex))
	{
		return nullptr;
	}
	return Scene->PrimitiveData.InstanceData[PersistentIndex].GetDataBuffers(); 
}

TConstArrayView<int32> FPrimitiveSceneInfo::GetDistanceFieldInstanceIndices() const
{
	if (Scene && PersistentIndex.IsValid())
	{
		return Scene->GetExtension<FDistanceFieldSceneExtension>().GetPrimitiveInstanceIndices(PersistentIndex);
	}
	return TConstArrayView<int32>();
}

bool FPrimitiveSceneInfo::RequestGPUSceneUpdate(EPrimitiveDirtyState PrimitiveDirtyState)
{
	if (Scene && IsIndexValid())
	{
		Scene->GPUScene.AddPrimitiveToUpdate(GetPersistentIndex(), PrimitiveDirtyState);
		return true;
	}

	return false;
}

uint32 FPrimitiveSceneInfo::GetMemoryFootprint()
{
	return sizeof( *this ) + HitProxies.GetAllocatedSize();
}

int32 FPrimitiveSceneInfo::GetLightmapDataOffset() const
{
	return Scene->GPUScene.GetLightmapDataOffset(PersistentIndex);
}

int32 FPrimitiveSceneInfo::GetNumLightmapDataEntries() const
{
	return Scene->GPUScene.GetNumLightmapDataEntries(PersistentIndex);
}

void FPrimitiveSceneInfo::GetStaticMeshesLODRange(int8& OutMinLOD, int8& OutMaxLOD) const
{
	if (PersistentIndex.IsValid())
	{
		const auto StaticMeshesView = Scene->GetExtension<FStaticMeshSceneExtension>().GetStaticMeshes().GetReadView();
		FStaticMeshSceneExtension::GetStaticMeshesLODRange(StaticMeshesView[PersistentIndex], OutMinLOD, OutMaxLOD);
	}
	else
	{
		OutMinLOD = MAX_int8;
		OutMaxLOD = 0;
	}
}

const FMeshBatch* FPrimitiveSceneInfo::GetMeshBatch(int8 InLODIndex) const
{
	if (PersistentIndex.IsValid())
	{
		const auto StaticMeshesView = Scene->GetExtension<FStaticMeshSceneExtension>().GetStaticMeshes().GetReadView();
		const FStaticMeshSceneExtension::FStaticMeshes& StaticMeshesEntry = StaticMeshesView[PersistentIndex];
		if (StaticMeshesEntry.Meshes.IsValidIndex(InLODIndex))
		{
			return &StaticMeshesEntry.Meshes[InLODIndex];
		}
	}

	return nullptr;
}

int32 FPrimitiveSceneInfo::GetNumStaticMeshes() const
{
	if (!PersistentIndex.IsValid())
	{
		return 0;
	}

	const auto StaticMeshesView = Scene->GetExtension<FStaticMeshSceneExtension>().GetStaticMeshes().GetReadView();
	return StaticMeshesView[PersistentIndex].Meshes.Num();
}

int32 FPrimitiveSceneInfo::GetInstanceSceneDataOffset() const 
{ 
	return Scene->PrimitiveData.InstanceDataAllocations[PersistentIndex].InstanceSceneDataOffset; 
}

int32 FPrimitiveSceneInfo::GetNumInstanceSceneDataEntries() const 
{ 
	return Scene->PrimitiveData.InstanceDataAllocations[PersistentIndex].NumInstanceSceneDataEntries; 
}

int32 FPrimitiveSceneInfo::GetInstancePayloadDataOffset() const 
{ 
	return Scene->PrimitiveData.InstanceDataAllocations[PersistentIndex].InstancePayloadDataOffset; 
}

int32 FPrimitiveSceneInfo::GetInstancePayloadDataStride() const 
{ 
	return Scene->PrimitiveData.InstanceDataAllocations[PersistentIndex].InstancePayloadDataStride; 
}

void FPrimitiveSceneInfo::UpdateComponentLastRenderTime(float CurrentWorldTime, bool bUpdateLastRenderTimeOnScreen)
{
	SceneData->SetLastRenderTime(CurrentWorldTime, bUpdateLastRenderTimeOnScreen);

	// Cheap inline gate: UpdateLastRenderTime is ENGINE_API (cross-DLL call from the Renderer
	// module), so without this the common SSAM-disabled path pays a function call per visible
	// primitive per view per frame just to early-return inside the callee.
	if (bUpdateLastRenderTimeOnScreen
		&& FSimpleStreamableAssetManager::IsEnabled()
		&& FSimpleStreamableAssetManager::ShouldConsiderVisibility())
	{
		FSimpleStreamableAssetManager::UpdateLastRenderTime(Proxy, CurrentWorldTime);
	}

#if UE_WITH_PSO_PRECACHING
	Proxy->BoostPrecachedPSORequestsOnDraw();
#endif
}

FString FPrimitiveSceneInfo::GetFullnameForDebuggingOnly() const
{
	if (PrimitiveComponentInterfaceForDebuggingOnly)
	{
		return PrimitiveComponentInterfaceForDebuggingOnly->GetUObject()->GetFullGroupName(false);
	}

	return FString("Unknown Object");
}

FString FPrimitiveSceneInfo::GetOwnerActorNameOrLabelForDebuggingOnly() const
{
	if (PrimitiveComponentInterfaceForDebuggingOnly)
	{
		return PrimitiveComponentInterfaceForDebuggingOnly->GetOwnerName();
	}
	
	return FString("Unknown Object");
}

UPrimitiveComponent* FPrimitiveSceneInfo::GetComponentForDebugOnly() const
{
	if (PrimitiveComponentInterfaceForDebuggingOnly)
	{
		return Cast<UPrimitiveComponent>(PrimitiveComponentInterfaceForDebuggingOnly->GetUObject());
	}

	return nullptr;
}

IPrimitiveComponent* FPrimitiveSceneInfo::GetComponentInterfaceForDebugOnly() const 
{
	return PrimitiveComponentInterfaceForDebuggingOnly; 
}
