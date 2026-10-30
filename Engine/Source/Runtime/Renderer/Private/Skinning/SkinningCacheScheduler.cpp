// Copyright Epic Games, Inc. All Rights Reserved.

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

/** A plan's data, from LaunchPlan to Dispatch (same graph). */
struct FSkinningCacheUpdate
{
	UE::SkinningCache::FUpdatePacket* Packet = nullptr;
};

RDG_REGISTER_BLACKBOARD_STRUCT(FSkinningCacheUpdate)

namespace UE::SkinningCacheScheduler::Private
{
	// A variable reference, so it has no render thread copy.
	static int32 GRenderThreadSkeletalMeshLODBias = 0;

	static void MirrorSkeletalMeshLODBias()
	{
		static const IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.SkeletalMeshLODBias"));
		const int32 LODBias = CVar ? CVar->GetInt() : 0;

		ENQUEUE_RENDER_COMMAND(MirrorSkeletalMeshLODBias)([LODBias](FRHICommandListImmediate&)
		{
			GRenderThreadSkeletalMeshLODBias = LODBias;
		});
	}

	static FAutoConsoleVariableSink CVarSkeletalMeshLODBiasSink(FConsoleCommandDelegate::CreateStatic(&MirrorSkeletalMeshLODBias));

	static TSharedRef<FSkinningCache> CreateCache(EShaderPlatform ShaderPlatform, TSharedRef<FSkinningDynamicMeshBounds> DynamicMeshBounds)
	{
		const bool bUsesVertexStreams = FSkinnedGeometryVertexFactory::GetSkinningCacheVertexFetch(ShaderPlatform) != FSkinnedGeometryVertexFactory::EVertexFetch::ShaderResource;
		const EBufferUsageFlags StorageUsage = bUsesVertexStreams ? EBufferUsageFlags::VertexBuffer : EBufferUsageFlags::None;
		TSharedRef<UE::SkinningCache::FStorage> Storage = MakeShared<UE::SkinningCache::FStorage>(UE::SkinningCache::FStorage::DefaultReservedBytes, TEXT("SkinningCache.Vertices"), StorageUsage);
		return MakeShared<FSkinningCache>(MoveTemp(Storage), MoveTemp(DynamicMeshBounds), bUsesVertexStreams);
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

FSkinningCacheScheduler::FSkinningCacheScheduler(FScene& InScene, FDescribePrimitive InDescribePrimitive, FGetSingleMeshPose InGetSingleMeshPose)
	: Scene(InScene)
	, DescribePrimitive(MoveTemp(InDescribePrimitive))
	, GetSingleMeshPose(MoveTemp(InGetSingleMeshPose))
	, DynamicMeshBounds(MakeShared<FSkinningDynamicMeshBounds>())
	, Cache(UE::SkinningCacheScheduler::Private::CreateCache(InScene.GetShaderPlatform(), DynamicMeshBounds))
	, InstanceLODRanges(InScene.PrimitiveData)
{
#if RHI_RAYTRACING
	FRayTracingDynamicGeometryUpdateManager* DynamicGeometryUpdateManager = IsRayTracingAllowed() ? Scene.GetRayTracingDynamicGeometryUpdateManager() : nullptr;
	if (DynamicGeometryUpdateManager)
	{
		ENQUEUE_RENDER_COMMAND(RegisterSkinningCache)([DynamicGeometryUpdateManager, RegisteredCache = Cache](FRHICommandListImmediate&)
		{
			DynamicGeometryUpdateManager->RegisterExternalUpdater(RegisteredCache);
		});
	}
#endif
}

FSkinningCacheScheduler::~FSkinningCacheScheduler() = default;

void FSkinningCacheScheduler::AddPrimitive(int32 ScenePrimitiveId)
{
	SkinnedPrimitives.PadToNum(ScenePrimitiveId + 1, false);
	check(!SkinnedPrimitives[ScenePrimitiveId]);

	SkinnedPrimitives[ScenePrimitiveId] = true;
	++NumSkinnedPrimitives;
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

		if (KnownPrimitives.IsValidIndex(ScenePrimitiveId.Index))
		{
			KnownPrimitives[ScenePrimitiveId.Index] = false;
		}

		if (InvalidatedPrimitives.IsValidIndex(ScenePrimitiveId.Index))
		{
			InvalidatedPrimitives[ScenePrimitiveId.Index] = false;
		}

		if (SkinnedPrimitives.IsValidIndex(ScenePrimitiveId.Index) && SkinnedPrimitives[ScenePrimitiveId.Index])
		{
			SkinnedPrimitives[ScenePrimitiveId.Index] = false;
			--NumSkinnedPrimitives;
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

	KnownPrimitives.PadToNum(ScenePrimitiveId + 1, false);
	KnownPrimitives[ScenePrimitiveId] = true;
}

void FSkinningCacheScheduler::InvalidateInstances(int32 ScenePrimitiveId)
{
	Cache->MarkInstancesDirty(ScenePrimitiveId);
}

void FSkinningCacheScheduler::LaunchSelection(FRDGBuilder& GraphBuilder, UE::SkinningCache::Views::FViewSnapshots Views, const UE::Tasks::FTask& HeadersReady, bool bRunAsync)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FSkinningCacheScheduler::LaunchSelection);
	CSV_SCOPED_TIMING_STAT(SkinningRasterCache, SceneUpdateRenderThread);

	if (!UE::SkinningCache::IsAvailable(Scene.GetShaderPlatform()))
	{
		return;
	}

	const FSkinningTransformProvider* TransformProvider = Scene.GetExtensionPtr<FSkinningTransformProvider>();
	check(TransformProvider);

	const uint32 ProviderSerial = TransformProvider->GetRegistrationSerial();

	if (ProviderSerial != LastProviderSerial)
	{
		bAreAllPrimitivesInvalidated = true;
		LastProviderSerial = ProviderSerial;
	}

	// Without registered or skinned primitives the cache has no work: no plan, storage, uploads or skin pass.
	// Invalidations can't gate this: the header allocation task may still be writing them.
	if (!Cache->HasPrimitives() && (NumSkinnedPrimitives == 0))
	{
		return;
	}

	Cache->ApplyVisibilityFeedback();
	Cache->PrepareStorage(GraphBuilder);

	UE::SkinningCache::FUpdatePacket& Packet = *GraphBuilder.AllocObject<UE::SkinningCache::FUpdatePacket>(*DynamicMeshBounds);
	GraphBuilder.Blackboard.Create<FSkinningCacheUpdate>(FSkinningCacheUpdate{ .Packet = &Packet });

	FScenePrimitiveDataRenderer& PrimitiveData = Scene.PrimitiveData;

	SceneData::FParameters SelectParams = PrimitiveData.MakeParameters()
		.Read(PrimitiveData.InstanceData)
		.Write(InstanceLODRanges);

	Packet.SelectTask = ::SceneData::AddSetupTask(GraphBuilder, SelectParams,
		{
			.Prerequisites = { HeadersReady },
			.Priority = UE::Tasks::ETaskPriority::Normal,
			.bCondition = bRunAsync
		},
		[this, &Packet, Views = MoveTemp(Views), LODBias = UE::SkinningCacheScheduler::Private::GRenderThreadSkeletalMeshLODBias]
		{
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::RegisterPrimitives);

				const TBitArray<>& DescribedPrimitives = bAreAllPrimitivesInvalidated ? KnownPrimitives : InvalidatedPrimitives;

				for (const uint32 ScenePrimitiveId : UE::SkinningCache::EnumerateSetBits(DescribedPrimitives))
				{
					// Primitives removed since their invalidation have no descriptor.
					const TOptional<UE::SkinningCache::FPrimitiveDesc> Desc = DescribePrimitive(int32(ScenePrimitiveId));
					if (!Desc.IsSet())
					{
						continue;
					}

					Cache->UpdatePrimitive(int32(ScenePrimitiveId), Desc.GetValue(), Packet.DynamicMeshBoundsAllocator);

					const bool bHasRasterEntries = Desc->MeshObject
						&& (Desc->NumSlots > 0)
						&& (Desc->MeshKind == UE::SkinningCache::EMeshKind::Single)
						&& EnumHasAnyFlags(Desc->Use, UE::SkinningCache::EUse::Raster);

					if (bHasRasterEntries)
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

				const bool bRecomputesTangents = (Adjacencies.GetConfig().Mode != UE::SkinningCache::RecomputeTangents::EMode::Off)
					&& UE::SkinningCache::IsRecomputeTangentsAvailable(Scene.GetShaderPlatform());
				Packet.Adjacencies = bRecomputesTangents ? &Adjacencies : nullptr;
			}

			const FScenePrimitiveData::TReadViewSparse<FPrimitiveInstanceData> InstanceDatas = Scene.PrimitiveData.InstanceData.GetReadView();

			const auto GetInstanceData = [&InstanceDatas](int32 PrimitiveIndex)
			{
				return FPrimitiveInstanceData::GetDataBuffers(InstanceDatas, SceneData::FPrimitiveId{ PrimitiveIndex });
			};

			Cache->SelectInstanceLODs(Views, LODBias, GetInstanceData, GetSingleMeshPose, Packet);

			// The LOD ranges relevance reads.
			{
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

				for (const UE::SkinningCache::FSelectedLODs& Range : Packet.SelectedLODs)
				{
					RangesRW[SceneData::FPrimitiveId{ Range.PrimitiveIndex }] = { .Min = uint8(Range.LODs.Min), .Max = uint8(Range.LODs.Max) };
					InstanceLODRangePrimitives.Add(Range.PrimitiveIndex);
				}
			}
		});
}

bool FSkinningCacheScheduler::IsUpdating(FRDGBuilder& GraphBuilder) const
{
	return UE::SkinningCacheScheduler::Private::FindPacket(GraphBuilder) != nullptr;
}

bool FSkinningCacheScheduler::IsDispatchPending(FRDGBuilder& GraphBuilder) const
{
	const UE::SkinningCache::FUpdatePacket* Packet = UE::SkinningCacheScheduler::Private::FindPacket(GraphBuilder);
	return Packet && !Packet->bIsSkinPassAdded;
}

TBitArray<SceneRenderingBitArrayAllocator>* FSkinningCacheScheduler::AllocateActiveSlots(FRDGBuilder& GraphBuilder, int32 ScenePrimitiveId, uint32 NumSlots)
{
	UE::SkinningCache::FUpdatePacket* Packet = UE::SkinningCacheScheduler::Private::FindPacket(GraphBuilder);
	check(Packet);

	TBitArray<SceneRenderingBitArrayAllocator>* Bits = GraphBuilder.AllocObject<TBitArray<SceneRenderingBitArrayAllocator>>(false, int32(NumSlots));
	Packet->ActiveSlotsByPrimitive.Add({ ScenePrimitiveId, Bits });
	return Bits;
}

void FSkinningCacheScheduler::LaunchPlan(FRDGBuilder& GraphBuilder, const FSkinningDeformationInputs* DeformationInputs)
{
	UE::SkinningCache::FUpdatePacket* Packet = UE::SkinningCacheScheduler::Private::FindPacket(GraphBuilder);
	if (!Packet)
	{
		return;
	}

	Packet->bIsFirstPlanOfFrame = (LastPlanFrame != GFrameCounterRenderThread);
	LastPlanFrame = GFrameCounterRenderThread;
	Packet->bIsPlanned = true;
	Packet->DeformationInputs = DeformationInputs;

	Packet->PlanTask = GraphBuilder.AddCommandListSetupTask([this, Packet](FRHICommandList& RHICmdList)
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

		Cache->Plan(RHICmdList, *Packet, GetSceneInstances);

	}, MakeArrayView({ Packet->SelectTask, FSkinningDeformationInputs::GetGatherTask(GraphBuilder) }));
}

bool FSkinningCacheScheduler::CommitPlan(FRDGBuilder& GraphBuilder)
{
	UE::SkinningCache::FUpdatePacket* Packet = UE::SkinningCacheScheduler::Private::FindPacket(GraphBuilder);
	if (!Packet || Packet->bIsCommitted)
	{
		return false;
	}

	check(Packet->bIsPlanned);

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

void FSkinningCacheScheduler::ReserveInstanceStates(FRDGBuilder& GraphBuilder)
{
	if (!UE::SkinningCache::IsAvailable(Scene.GetShaderPlatform()))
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

		Packet->BuiltAdjacencies = Adjacencies.AddBuildPasses(GraphBuilder);

		Cache->Dispatch(GraphBuilder, SceneInputs, *Packet);
	}
}

void FSkinningCacheScheduler::CaptureVisibilityFeedback(FRDGBuilder& GraphBuilder)
{
	Cache->GetInstances().CaptureVisibilityFeedback(GraphBuilder);
}