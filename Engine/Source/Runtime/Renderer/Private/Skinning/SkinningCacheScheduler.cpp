// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Skinning/SkinningCacheScheduler.h"

#include "SkinningSceneExtensionInterface.h"
#include "RayTracingDynamicGeometryUpdateManager.h"
#include "RenderGraphBuilder.h"
#include "RenderUtils.h"
#include "ScenePrimitiveDataRenderer.h"
#include "ScenePrivate.h"
#include "Skinning/SkinningCacheAlgorithms.h"
#include "Skinning/SkinningDeformationInputs.h"
#include "Skinning/SkinningTransformProvider.h"
#include "SkinnedGeometryVertexFactory.h"
#include "RayTracing/RayTracingInstanceCulling.h"
#include "SceneRendering.h"

/** A plan's data, from LaunchPlan to Dispatch (same graph). */
struct FSkinningCacheUpdate
{
	UE::SkinningCache::FUpdatePacket* Packet = nullptr;
};

RDG_REGISTER_BLACKBOARD_STRUCT(FSkinningCacheUpdate)

namespace UE::SkinningCacheScheduler::Private
{
	static int32 GetSkeletalMeshLODBias()
	{
		static const TConsoleVariableData<int32>* CVar = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.SkeletalMeshLODBias"));
		return CVar ? CVar->GetValueOnRenderThread() : 0;
	}

	static TSharedRef<FSkinningCache> CreateCache(EShaderPlatform ShaderPlatform, TSharedRef<FSkinningDynamicMeshBounds> DynamicMeshBounds)
	{
		const bool bUsesVertexStreams = FSkinnedGeometryVertexFactory::GetSkinningCacheVertexFetch(ShaderPlatform) != FSkinnedGeometryVertexFactory::EVertexFetch::ShaderResource;
		const EBufferUsageFlags StorageUsage = bUsesVertexStreams ? EBufferUsageFlags::VertexBuffer : EBufferUsageFlags::None;
		TSharedRef<UE::SkinningCache::FStorage> Storage = MakeShared<UE::SkinningCache::FStorage>(UE::SkinningCache::GetEntryAlignmentBytes(), UE::SkinningCache::FStorage::DefaultReservedBytes, TEXT("SkinningCache.Vertices"), StorageUsage);
		const bool bIsRecomputeTangentsAvailable = UE::SkinningCache::IsRecomputeTangentsAvailable(ShaderPlatform);
		return MakeShared<FSkinningCache>(MoveTemp(Storage), MoveTemp(DynamicMeshBounds), bUsesVertexStreams, bIsRecomputeTangentsAvailable);
	}

	static UE::SkinningCache::FUpdatePacket* FindPacket(FRDGBuilder& GraphBuilder)
	{
		const FSkinningCacheUpdate* Update = GraphBuilder.Blackboard.Get<FSkinningCacheUpdate>();
		return Update ? Update->Packet : nullptr;
	}
}

UE::Tasks::FTask UE::SkinningCache::GetPlanTask(FRDGBuilder& GraphBuilder)
{
	const UE::SkinningCache::FUpdatePacket* Packet = UE::SkinningCacheScheduler::Private::FindPacket(GraphBuilder);
	return Packet ? Packet->PlanTask : UE::Tasks::FTask();
}

FSkinningCacheScheduler::FSkinningCacheScheduler(FScene& InScene, FDescribePrimitive InDescribePrimitive, FGetSingleMeshPose InGetSingleMeshPose, FQueryActiveSlots InQueryActiveSlots)
	: Scene(InScene)
	, DescribePrimitive(MoveTemp(InDescribePrimitive))
	, GetSingleMeshPose(MoveTemp(InGetSingleMeshPose))
	, QueryActiveSlots(MoveTemp(InQueryActiveSlots))
	, DynamicMeshBounds(MakeShared<FSkinningDynamicMeshBounds>())
	, Cache(UE::SkinningCacheScheduler::Private::CreateCache(InScene.GetShaderPlatform(), DynamicMeshBounds))
	, InstanceLODRanges(InScene.PrimitiveData)
{
#if RHI_RAYTRACING
	FRayTracingDynamicGeometryUpdateManager* DynamicGeometryUpdateManager = IsRayTracingAllowed() ? Scene.GetRayTracingDynamicGeometryUpdateManager() : nullptr;
	if (DynamicGeometryUpdateManager)
	{
		const TSharedRef<IRayTracingExternalGeometryUpdater> Updater(Cache, &Cache->GetRayTracingUpdater());
		ENQUEUE_RENDER_COMMAND(RegisterSkinningRayTracingUpdater)([DynamicGeometryUpdateManager, Updater](FRHICommandListImmediate&)
		{
			DynamicGeometryUpdateManager->RegisterExternalUpdater(Updater);
		});
	}
#endif
}

FSkinningCacheScheduler::~FSkinningCacheScheduler() = default;

int32 FSkinningCacheScheduler::AddPrimitive(int32 ScenePrimitiveId, const FSkeletalMeshObject* MeshObject, UE::SkinningCache::EMeshKind MeshKind, UE::SkinningCache::ERayTracingCullingFlags RayTracingCullingFlags, bool bStartsDemotable)
{
	Primitives.PadToNum(ScenePrimitiveId + 1, false);
	check(!Primitives[ScenePrimitiveId]);

	Primitives[ScenePrimitiveId] = true;

	PrimitiveRayTracingCullingFlags.PadToNum(ScenePrimitiveId + 1, UE::SkinningCache::ERayTracingCullingFlags::None);
	PrimitiveRayTracingCullingFlags[ScenePrimitiveId] = RayTracingCullingFlags;
	return Cache->AddPrimitive(ScenePrimitiveId, MeshObject, MeshKind, bStartsDemotable);
}

void FSkinningCacheScheduler::RemovePrimitives(TConstArrayView<SceneData::FPrimitiveId> RemovedPrimitiveIds)
{
	// Without a plan in the previous frame (or this one) the older candidates expire before this update's removals join them. The last
	// plan finished with its graph (RDG completes setup tasks before executing), so the cache is free here.
	if (LastPlanFrame + 1 < GFrameCounterRenderThread)
	{
		Cache->ReleaseHandOffPrimitives();
	}

	for (SceneData::FPrimitiveId ScenePrimitiveId : RemovedPrimitiveIds)
	{
		Cache->RemovePrimitive(ScenePrimitiveId.Index);
		Adjacencies.RemovePrimitive(ScenePrimitiveId.Index);

		if (InvalidatedPrimitives.IsValidIndex(ScenePrimitiveId.Index))
		{
			InvalidatedPrimitives[ScenePrimitiveId.Index] = false;
		}

		if (Primitives.IsValidIndex(ScenePrimitiveId.Index))
		{
			Primitives[ScenePrimitiveId.Index] = false;
		}
	}
}

TArray<FSkinningCache::FVertexFactoryChange> FSkinningCacheScheduler::TakeVertexFactoryChanges()
{
	return Cache->TakeVertexFactoryChanges();
}

void FSkinningCacheScheduler::InvalidatePrimitive(int32 ScenePrimitiveId)
{
	InvalidatedPrimitives.PadToNum(ScenePrimitiveId + 1, false);
	InvalidatedPrimitives[ScenePrimitiveId] = true;
}

void FSkinningCacheScheduler::InvalidateInstances(int32 ScenePrimitiveId)
{
	Cache->MarkInstancesDirty(ScenePrimitiveId);
}

void FSkinningCacheScheduler::LaunchPlan(
	FRDGBuilder& GraphBuilder,
	UE::SkinningCache::Views::FViewSnapshots Views,
	TConstArrayView<FRayTracingCullingParameters> RayTracingCullingViews,
	const UE::Tasks::FTask& HeadersReady,
	const FSkinningDeformationInputs* DeformationInputs,
	bool bRunAsync)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FSkinningCacheScheduler::LaunchPlan);
	CSV_SCOPED_TIMING_STAT(SkinningRasterCache, SceneUpdateRenderThread);

	if (!UE::SkinningCache::IsEnabled(Scene.GetShaderPlatform()))
	{
		return;
	}

	const uint32 ProviderSerial = Scene.GetExtension<FSkinningTransformProvider>().GetRegistrationSerial();

	if (ProviderSerial != LastProviderSerial)
	{
		bAreAllPrimitivesInvalidated = true;
		LastProviderSerial = ProviderSerial;
	}

	// Without registered or skinned primitives the cache has no work: no plan, storage, uploads or skin pass.
	// Invalidations can't gate this: the header allocation task may still be writing them.
	if (!Cache->HasPrimitives() && !Primitives.Contains(true))
	{
		return;
	}

	Cache->ApplyVisibilityFeedback();

	UE::SkinningCache::FUpdatePacket& Packet = *GraphBuilder.AllocObject<UE::SkinningCache::FUpdatePacket>();
	GraphBuilder.Blackboard.Create<FSkinningCacheUpdate>(FSkinningCacheUpdate{ .Packet = &Packet });

	Cache->PrepareStorage(GraphBuilder, Packet);

	Packet.FrameNumber = GFrameCounterRenderThread;

	// Readers wait for the switch only when the plan can turn primitives away; otherwise their raster modes are already final.
	RasterModeTask = Cache->CanDemoteRaster() ? UE::Tasks::FTask(Packet.RasterModeTask) : UE::Tasks::FTask();
	LastPlanFrame = GFrameCounterRenderThread;
	Packet.DeformationInputs = DeformationInputs;

	FScenePrimitiveDataRenderer& PrimitiveData = Scene.PrimitiveData;

	SceneData::FParameters SelectParams = PrimitiveData.MakeParameters()
		.Read(PrimitiveData.InstanceData)
		.Read(PrimitiveData.PrimitiveBounds)
		.Write(InstanceLODRanges);

#if RHI_RAYTRACING
	TArray<FRayTracingCullingParameters, TInlineAllocator<4>> RayTracingCullings(RayTracingCullingViews);
#else
	TArray<int32> RayTracingCullings;
#endif

	Packet.SelectTask = ::SceneData::AddSetupTask(GraphBuilder, SelectParams,
		{
			.Prerequisites = { HeadersReady },
			.Priority = UE::Tasks::ETaskPriority::Normal,
			.bCondition = bRunAsync
		},
		[this, &Packet, Views = MoveTemp(Views), RayTracingCullings = MoveTemp(RayTracingCullings), LODBias = UE::SkinningCacheScheduler::Private::GetSkeletalMeshLODBias()]
		{
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::RegisterPrimitives);

				const TBitArray<>& DescribedPrimitives = bAreAllPrimitivesInvalidated ? Primitives : InvalidatedPrimitives;
				const bool bIsRecomputeTangentsAvailable = UE::SkinningCache::IsRecomputeTangentsAvailable(Scene.GetShaderPlatform());

				for (const uint32 ScenePrimitiveId : UE::SkinningCache::EnumerateSetBits(DescribedPrimitives))
				{
					// Primitives removed since their invalidation have no descriptor.
					const TOptional<UE::SkinningCache::FPrimitiveDesc> Desc = DescribePrimitive(int32(ScenePrimitiveId));
					if (!Desc.IsSet())
					{
						continue;
					}

					Cache->UpdatePrimitive(int32(ScenePrimitiveId), Desc.GetValue());

					const bool bNeedsAdjacency = bIsRecomputeTangentsAvailable
						&& Desc->MeshObject
						&& (Desc->NumSlots > 0)
						&& (Desc->MeshKind == UE::SkinningCache::EMeshKind::Single)
						&& EnumHasAnyFlags(Desc->Use, UE::SkinningCache::EUse::Raster);

					if (bNeedsAdjacency)
					{
						Adjacencies.AddPrimitive(int32(ScenePrimitiveId), Desc->MeshObject->GetSkeletalMeshRenderData());
					}
					else
					{
						Adjacencies.RemovePrimitive(int32(ScenePrimitiveId));
					}
				}

				InvalidatedPrimitives.Reset();
				bAreAllPrimitivesInvalidated = false;

				Adjacencies.Update();

				const UE::SkinningCache::RecomputeTangents::EMode RecomputeMode = UE::SkinningCache::RecomputeTangents::SelectMode(Adjacencies.GetConfig().Mode, bIsRecomputeTangentsAvailable);
				const bool bRecomputesTangents = RecomputeMode != UE::SkinningCache::RecomputeTangents::EMode::Off;
				Packet.Adjacencies = bRecomputesTangents ? &Adjacencies : nullptr;
			}

			const FScenePrimitiveData::TReadViewSparse<FPrimitiveInstanceData> InstanceDatas = Scene.PrimitiveData.InstanceData.GetReadView();

			const auto GetInstanceData = [&InstanceDatas](int32 PrimitiveIndex)
			{
				return FPrimitiveInstanceData::GetDataBuffers(InstanceDatas, SceneData::FPrimitiveId{ PrimitiveIndex });
			};

			// The LOD ranges relevance reads.
			FScenePrimitiveData::TWriteViewDirect<UE::InstanceLODOverrides::FRange> RangesRW = InstanceLODRanges.GetWriteView();

			// Primitives removed since the last write have released their scene primitive id already.
			for (int32 PrimitiveIndex : InstanceLODRangePrimitives)
			{
				const SceneData::FPrimitiveId ScenePrimitiveId{ PrimitiveIndex };
				if (RangesRW.IsValidId(ScenePrimitiveId))
				{
					RangesRW[ScenePrimitiveId] = UE::InstanceLODOverrides::FRange();
				}
			}

			InstanceLODRangePrimitives.Reset();

			const auto SetUsedLODs = [this, &RangesRW](int32 PrimitiveIndex, UE::SkinningCache::FLODRange UsedLODs)
			{
				RangesRW[SceneData::FPrimitiveId{ PrimitiveIndex }] = { .Min = uint8(UsedLODs.Min), .Max = uint8(UsedLODs.Max) };
				InstanceLODRangePrimitives.Add(PrimitiveIndex);
			};

#if RHI_RAYTRACING
			const auto PrimitiveBounds = Scene.PrimitiveData.PrimitiveBounds.GetReadView();

			// Keeps a superset of the primitives ray tracing visibility keeps: skips its culling by primitive flags and keeps grouped
			// primitives whenever a view culls by group.
			const auto IsCulledForRayTracing = [this, &RayTracingCullings, &PrimitiveBounds](int32 ScenePrimitiveId)
			{
				if (RayTracingCullings.IsEmpty())
				{
					return false;
				}

				const FPrimitiveBounds& Bounds = PrimitiveBounds[SceneData::FPrimitiveId{ ScenePrimitiveId }];
				const UE::SkinningCache::ERayTracingCullingFlags CullingFlags = PrimitiveRayTracingCullingFlags[ScenePrimitiveId];
				const bool bIsFarFieldPrimitive = EnumHasAnyFlags(CullingFlags, UE::SkinningCache::ERayTracingCullingFlags::FarField);
				const bool bIsGrouped = EnumHasAnyFlags(CullingFlags, UE::SkinningCache::ERayTracingCullingFlags::Grouped);

				for (const FRayTracingCullingParameters& CullingParameters : RayTracingCullings)
				{
					const bool bIsKeptForGroup = bIsGrouped && CullingParameters.bCullUsingGroupIds;
					if (bIsKeptForGroup || !RayTracing::ShouldCullBounds(CullingParameters, Bounds.BoxSphereBounds, Bounds.MinDrawDistance, bIsFarFieldPrimitive))
					{
						return false;
					}
				}

				return true;
			};
#else
			const auto IsCulledForRayTracing = [](int32 ScenePrimitiveId)
			{
				return false;
			};
#endif

			Cache->SelectInstanceLODs(Views, LODBias, GetInstanceData, GetSingleMeshPose, IsCulledForRayTracing, SetUsedLODs, Packet);
		});

	Packet.PlanTask = GraphBuilder.AddCommandListSetupTask([this, &Packet](FRHICommandList& RHICmdList)
	{
		const auto GetSceneInstances = [this](int32 PrimitiveIndex)
		{
			const FPrimitiveSceneInfo* SceneInfo = Scene.GetPrimitiveSceneInfo(SceneData::FPrimitiveId{ PrimitiveIndex });
			if (!SceneInfo || SceneInfo->GetInstanceSceneDataOffset() == INDEX_NONE)
			{
				return FSkinningCacheInstances::FSceneInstances();
			}

			checkf(SceneInfo->Proxy->IsSkinnedMesh(), TEXT("Instance LOD overrides require PRIMITIVE_SCENE_DATA_FLAG_SKINNED_MESH: culling skips the state load for other primitives."));

			return FSkinningCacheInstances::FSceneInstances
			{
				.FirstInstanceId = uint32(SceneInfo->GetInstanceSceneDataOffset()),
				.NumInstances = uint32(SceneInfo->GetNumInstanceSceneDataEntries())
			};
		};

		Cache->Plan(RHICmdList, Packet, GetSceneInstances, QueryActiveSlots);

	}, MakeArrayView({ Packet.SelectTask, FSkinningDeformationInputs::GetGatherTask(GraphBuilder) }));
}

bool FSkinningCacheScheduler::IsDispatchPending(FRDGBuilder& GraphBuilder) const
{
	const UE::SkinningCache::FUpdatePacket* Packet = UE::SkinningCacheScheduler::Private::FindPacket(GraphBuilder);
	return Packet && !Packet->bIsSkinPassAdded;
}

bool FSkinningCacheScheduler::CommitPlan(FRDGBuilder& GraphBuilder)
{
	UE::SkinningCache::FUpdatePacket* Packet = UE::SkinningCacheScheduler::Private::FindPacket(GraphBuilder);
	if (!Packet || Packet->bIsCommitted)
	{
		return false;
	}

	Packet->bIsCommitted = true;

	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::WaitForSelection);
		Packet->SelectTask.Wait();
	}

	if (!Cache->IsAsyncPlanSupported())
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::WaitForPlan);
		Packet->PlanTask.Wait();
	}

	Packet->Capacities.States.NumSceneInstances = uint32(Scene.GPUScene.GetNumInstances());
	Cache->CommitPlan(GraphBuilder, *Packet);
	return true;
}

void FSkinningCacheScheduler::CompleteRasterModeTask(FRDGBuilder& GraphBuilder, const UE::Tasks::FTask& InlineSwitchTask)
{
	UE::SkinningCache::FUpdatePacket* Packet = UE::SkinningCacheScheduler::Private::FindPacket(GraphBuilder);
	if (!Packet || Packet->RasterModeTask.IsCompleted())
	{
		return;
	}

	Packet->RasterModeTask.AddPrerequisites(InlineSwitchTask);
	Packet->RasterModeTask.Trigger();
}

void FSkinningCacheScheduler::ReserveInstanceStates(FRDGBuilder& GraphBuilder)
{
	if (!UE::SkinningCache::IsEnabled(Scene.GetShaderPlatform()))
	{
		return;
	}

	Cache->GetInstances().ReserveInstanceStates(GraphBuilder, uint32(Scene.GPUScene.GetNumInstances()));
}

void FSkinningCacheScheduler::Dispatch(FRDGBuilder& GraphBuilder, const UE::SkinningCache::FSceneInputs& SceneInputs)
{
	if (UE::SkinningCache::FUpdatePacket* Packet = UE::SkinningCacheScheduler::Private::FindPacket(GraphBuilder))
	{
		check(Packet->bIsCommitted);

		const TArray<FRDGBufferRef, SceneRenderingAllocator> BuiltAdjacencies = Adjacencies.AddBuildPasses(GraphBuilder);

		Cache->Dispatch(GraphBuilder, SceneInputs, BuiltAdjacencies, *Packet);
		Cache->BindStorage(GraphBuilder, *Packet);
	}
}

void FSkinningCacheScheduler::CaptureVisibilityFeedback(FRDGBuilder& GraphBuilder)
{
	Cache->GetInstances().CaptureVisibilityFeedback(GraphBuilder);
}