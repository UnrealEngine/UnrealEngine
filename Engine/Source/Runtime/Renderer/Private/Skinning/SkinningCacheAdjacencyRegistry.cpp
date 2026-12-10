// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Skinning/SkinningCacheAdjacencyRegistry.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "RenderUtils.h"
#include "SkinningCacheDefinitions.h"

bool UE::SkinningCache::RecomputeTangents::IsWithinTypedViewLimit(uint32 NumVertices, uint32 NumTriangles, uint32 NumTexCoords)
{
	const uint64 NumAdjacencyElements = UE::HLSL::GetSkinningCacheNumAdjacencyWords(NumVertices, NumTriangles);
	const uint64 NumTexCoordElements = uint64(NumVertices) * NumTexCoords;
	const uint64 NumDuplicateRangeElements = uint64(NumVertices) * 2;
	const uint64 NumTypedViewElements = FMath::Max3(NumAdjacencyElements, NumTexCoordElements, NumDuplicateRangeElements);
	return NumTypedViewElements <= UE::SkinningCache::GetMaxTypedViewElements();
}

UE::SkinningCache::RecomputeTangents::FLODBits UE::SkinningCache::RecomputeTangents::GetRecomputedLODs(const FSkeletalMeshRenderData& RenderData, EMode Mode)
{
	FLODBits RecomputedLODs = 0;
	const int32 NumLODs = FMath::Min(RenderData.LODRenderData.Num(), MaxRegisteredLODs);
	for (int32 LODIndex = 0; LODIndex < NumLODs; ++LODIndex)
	{
		for (const FSkelMeshRenderSection& RenderSection : RenderData.LODRenderData[LODIndex].RenderSections)
		{
			const FSection Section =
			{
				  .NumTriangles = RenderSection.bDisabled ? 0 : RenderSection.NumTriangles
				, .bIsFlagged = RenderSection.bRecomputeTangent
			};

			if (IsSectionRecomputed(Mode, Section))
			{
				RecomputedLODs |= FLODBits(1) << LODIndex;
				break;
			}
		}
	}

	return RecomputedLODs;
}

UE::SkinningCache::RecomputeTangents::FLODBits UE::SkinningCache::RecomputeTangents::GetNeededLODs(int32 FirstResidentLOD, FLODBits RecomputedLODs, bool bHasPrimitives)
{
	if (!bHasPrimitives || FirstResidentLOD < 0 || FirstResidentLOD >= MaxRegisteredLODs)
	{
		return 0;
	}

	const FLODBits ResidentLODs = ~((FLODBits(1) << FirstResidentLOD) - 1);
	return RecomputedLODs & ResidentLODs;
}

UE::SkinningCache::RecomputeTangents::FLODChanges UE::SkinningCache::RecomputeTangents::DiffLODs(FLODBits AdjacencyLODs, FLODBits NeededLODs)
{
	return
	{
		.Build = NeededLODs & ~AdjacencyLODs,
		.Release = AdjacencyLODs & ~NeededLODs
	};
}

void UE::SkinningCache::RecomputeTangents::FAdjacencyRegistry::AddPrimitive(int32 PrimitiveIndex, const FSkeletalMeshRenderData& RenderData)
{
	if (AssetHandleByPrimitive.IsValidIndex(PrimitiveIndex) && AssetHandleByPrimitive[PrimitiveIndex] != INDEX_NONE)
	{
		if (Assets[AssetHandleByPrimitive[PrimitiveIndex]].RenderData == &RenderData)
		{
			return;
		}

		RemovePrimitive(PrimitiveIndex);
	}

	int32& AssetHandle = AssetHandles.FindOrAdd(&RenderData, INDEX_NONE);
	if (AssetHandle == INDEX_NONE)
	{
		AssetHandle = Assets.Emplace();
		Assets[AssetHandle].RenderData = &RenderData;
		Assets[AssetHandle].Handle = AssetHandle;
	}

	++Assets[AssetHandle].NumPrimitives;

	if (PrimitiveIndex >= AssetHandleByPrimitive.Num())
	{
		const int32 FirstAdded = AssetHandleByPrimitive.Num();
		const int32 NumAdded = PrimitiveIndex + 1 - FirstAdded;
		AssetHandleByPrimitive.AddUninitialized(NumAdded);
		for (int32& Handle : MakeArrayView(AssetHandleByPrimitive.GetData() + FirstAdded, NumAdded))
		{
			Handle = INDEX_NONE;
		}
	}

	AssetHandleByPrimitive[PrimitiveIndex] = AssetHandle;
}

void UE::SkinningCache::RecomputeTangents::FAdjacencyRegistry::RemovePrimitive(int32 PrimitiveIndex)
{
	if (!AssetHandleByPrimitive.IsValidIndex(PrimitiveIndex) || AssetHandleByPrimitive[PrimitiveIndex] == INDEX_NONE)
	{
		return;
	}

	const int32 AssetHandle = AssetHandleByPrimitive[PrimitiveIndex];
	AssetHandleByPrimitive[PrimitiveIndex] = INDEX_NONE;

	FAsset& Asset = Assets[AssetHandle];
	--Asset.NumPrimitives;
	if (Asset.NumPrimitives > 0)
	{
		return;
	}

	const bool bHasPrimitives = false;
	ApplyLODChanges(AssetHandle, DiffLODs(Asset.AdjacencyLODs, GetNeededLODs(Asset.FirstResidentLOD, Asset.RecomputedLODs, bHasPrimitives)));

	AssetHandles.Remove(Asset.RenderData);
	Assets.RemoveAt(AssetHandle);
}

void UE::SkinningCache::RecomputeTangents::FAdjacencyRegistry::Update()
{
	const FConfig NewConfig = ReadConfig();
	if (NewConfig != Config)
	{
		Config = NewConfig;
		++ConfigSerial;
	}

	for (FAsset& Asset : Assets)
	{
		const int32 FirstResidentLOD = Asset.RenderData->CurrentFirstLODIdx;
		const bool bIsNew = (Asset.FirstResidentLOD == INDEX_NONE);
		const bool bIsConfigStale = bIsNew || (Asset.ConfigSerial != ConfigSerial);
		if (!bIsConfigStale && Asset.FirstResidentLOD == FirstResidentLOD)
		{
			continue;
		}

		if (bIsConfigStale)
		{
			Asset.RecomputedLODs = GetRecomputedLODs(*Asset.RenderData, Config.Mode);
			Asset.ConfigSerial = ConfigSerial;
		}

		Asset.FirstResidentLOD = FirstResidentLOD;

		const bool bHasPrimitives = true;
		FLODChanges Changes = DiffLODs(Asset.AdjacencyLODs, GetNeededLODs(FirstResidentLOD, Asset.RecomputedLODs, bHasPrimitives));

		for (FLODBits Build = Changes.Build; Build != 0; Build &= Build - 1)
		{
			const int32 LODIndex = int32(FMath::CountTrailingZeros(Build));
			const FLODBits LODBit = FLODBits(1) << LODIndex;
			const FSkeletalMeshLODRenderData& LODData = Asset.RenderData->LODRenderData[LODIndex];
			const FSource Source = MakeSource(LODData, LODData.StaticVertexBuffers.ColorVertexBuffer);
			if (!IsWithinTypedViewLimit(Source.NumVertices, Source.NumTriangles, Source.NumTexCoords))
			{
				Changes.Build &= ~LODBit;
				Asset.RecomputedLODs &= ~LODBit;
				continue;
			}

			const bool bIsBuildable = Source.Indices && Source.TexCoords && (Source.NumTriangles > 0);
			if (!bIsBuildable)
			{
				Changes.Build &= ~LODBit;
				Asset.FirstResidentLOD = INDEX_NONE;
			}
		}

		ApplyLODChanges(Asset.Handle, Changes);
	}
}

void UE::SkinningCache::RecomputeTangents::FAdjacencyRegistry::ApplyLODChanges(int32 AssetHandle, const FLODChanges& Changes)
{
	FAsset& Asset = Assets[AssetHandle];

	for (FLODBits Release = Changes.Release; Release != 0; Release &= Release - 1)
	{
		const int32 LODIndex = int32(FMath::CountTrailingZeros(Release));
		TRefCountPtr<FAdjacency>& Adjacency = Asset.Adjacencies[LODIndex];
		if (Adjacency->Buffer)
		{
			AllocatedBytes -= Adjacency->Buffer->GetSize();
		}

		Adjacency.SafeRelease();
	}

	for (FLODBits Build = Changes.Build; Build != 0; Build &= Build - 1)
	{
		const int32 LODIndex = int32(FMath::CountTrailingZeros(Build));
		PendingBuilds.Add({ .AssetHandle = AssetHandle, .LODIndex = LODIndex });
	}

	const int32 NumAdjacencies = FMath::FloorLog2(Changes.Build | Asset.AdjacencyLODs | 1) + 1;
	if (Asset.Adjacencies.Num() < NumAdjacencies)
	{
		Asset.Adjacencies.SetNum(NumAdjacencies);
	}

	for (FLODBits Build = Changes.Build; Build != 0; Build &= Build - 1)
	{
		const int32 LODIndex = int32(FMath::CountTrailingZeros(Build));
		Asset.Adjacencies[LODIndex] = new FAdjacency();
	}

	Asset.AdjacencyLODs = (Asset.AdjacencyLODs & ~Changes.Release) | Changes.Build;
}

TArray<FRDGBufferRef, SceneRenderingAllocator> UE::SkinningCache::RecomputeTangents::FAdjacencyRegistry::AddBuildPasses(FRDGBuilder& GraphBuilder)
{
	TArray<FRDGBufferRef, SceneRenderingAllocator> BuiltBuffers;
	if (PendingBuilds.IsEmpty())
	{
		return BuiltBuffers;
	}

	RDG_EVENT_SCOPE(GraphBuilder, "SkinningCache.BuildAdjacencies");

	for (const FPendingBuild& Pending : PendingBuilds)
	{
		if (!Assets.IsValidIndex(Pending.AssetHandle))
		{
			continue;
		}

		FAsset& Asset = Assets[Pending.AssetHandle];
		const bool bIsWanted = (Asset.AdjacencyLODs & (FLODBits(1) << Pending.LODIndex)) != 0;
		if (!bIsWanted)
		{
			continue;
		}

		FAdjacency& Adjacency = *Asset.Adjacencies[Pending.LODIndex];
		if (Adjacency.Buffer)
		{
			continue;
		}

		const FSkeletalMeshLODRenderData& LODData = Asset.RenderData->LODRenderData[Pending.LODIndex];
		const FSource Source = MakeSource(LODData, LODData.StaticVertexBuffers.ColorVertexBuffer);
		check(Source.Indices && Source.NumVertices > 0 && Source.NumTriangles > 0);

		FRDGBufferRef Buffer = AddBuildAdjacencyPasses(GraphBuilder, Source.Indices, Source.NumVertices, Source.NumTriangles);
		Adjacency.Buffer = ConvertToExternalAccessBuffer(GraphBuilder, Buffer, ERHIAccess::SRVMask, ERHIPipeline::All);
		Adjacency.View = Adjacency.Buffer->GetOrCreateSRV(GraphBuilder.RHICmdList, FRHIBufferSRVCreateInfo(PF_R32_UINT));
		AllocatedBytes += Adjacency.Buffer->GetSize();
		BuiltBuffers.Add(Buffer);
	}

	PendingBuilds.Reset();
	return BuiltBuffers;
}

UE::SkinningCache::RecomputeTangents::FLODAdjacency UE::SkinningCache::RecomputeTangents::FAdjacencyRegistry::FindAdjacency(int32 PrimitiveIndex, int32 LODIndex) const
{
	const bool bIsRegistered = AssetHandleByPrimitive.IsValidIndex(PrimitiveIndex) && AssetHandleByPrimitive[PrimitiveIndex] != INDEX_NONE;
	if (!bIsRegistered || LODIndex < 0 || LODIndex >= MaxRegisteredLODs)
	{
		return {};
	}

	const FAsset& Asset = Assets[AssetHandleByPrimitive[PrimitiveIndex]];
	const FLODBits LODBit = FLODBits(1) << LODIndex;
	const bool bHasAdjacency = (Asset.AdjacencyLODs & LODBit) != 0;

	return
	{
		.Adjacency = bHasAdjacency ? Asset.Adjacencies[LODIndex].GetReference() : nullptr,
		.bIsRecomputed = (Asset.RecomputedLODs & LODBit) != 0
	};
}
