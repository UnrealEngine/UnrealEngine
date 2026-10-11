// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialCache/MaterialCacheSceneExtension.h"
#include "MaterialCache/MaterialCache.h"
#include "GlobalRenderResources.h"
#include "MaterialCache/MaterialCacheSceneFieldTree.h"
#include "MaterialCache/MaterialCacheGlobalFieldGrid.h"
#include "MaterialCache/MaterialCachePrimitiveData.h"
#include "MaterialCache/MaterialCacheField.h"
#include "MaterialCache/MaterialCacheFieldProvider.h"
#include "MaterialCache/MaterialCacheTagProvider.h"
#include "MaterialCache/MaterialCacheVirtualTextureRenderProxy.h"
#include "ShaderParameterMacros.h"
#include "SceneUniformBuffer.h"
#include "MaterialCacheDefinitions.h"
#include "ScenePrivate.h"
#include "MaterialCache/MaterialCacheVirtualTextureDescriptor.h"
#include "MaterialCache/MaterialCacheDescriptor.h"
#include "MaterialCache/MaterialCacheStats.h"
#include "Engine/World.h"

IMPLEMENT_SCENE_EXTENSION(FMaterialCacheSceneExtension);

DECLARE_MEMORY_STAT(TEXT("Scene primitives"), STAT_MaterialCacheCpu_ScenePrimitives, STATGROUP_MaterialCacheCPU);
DECLARE_MEMORY_STAT(TEXT("Scene field tree"), STAT_MaterialCacheCpu_SceneFieldTree, STATGROUP_MaterialCacheCPU);

BEGIN_SHADER_PARAMETER_STRUCT(FMaterialCacheFieldParameters, RENDERER_API)
	/** Local field data*/
	SHADER_PARAMETER_TEXTURE(Texture3D<float4>, FieldAtlas)
	SHADER_PARAMETER_SRV(StructuredBuffer<uint4>, FieldEntries)
	SHADER_PARAMETER_SRV(StructuredBuffer<uint2>, FieldBrickTable)
	SHADER_PARAMETER_SRV(StructuredBuffer<uint4>, FieldBrickBlocks)
	SHADER_PARAMETER_SRV(StructuredBuffer<uint2>, FieldBrickMoments)
	SHADER_PARAMETER(FVector3f, FieldInvAtlasSize)

	/** Global field data*/
	SHADER_PARAMETER_SRV(Buffer<uint>, FieldGlobalGrid)
	SHADER_PARAMETER_SRV(StructuredBuffer<uint>, FieldGlobalGridNodes)
	SHADER_PARAMETER_SRV(StructuredBuffer<uint2>, FieldGlobalGridContests)
	SHADER_PARAMETER_SRV(StructuredBuffer<uint2>, FieldGlobalGridBricks)
	SHADER_PARAMETER(FVector3f, FieldGlobalGridOriginHigh)
	SHADER_PARAMETER(FVector3f, FieldGlobalGridOriginLow)
	SHADER_PARAMETER(float, FieldGlobalGridInvCellSize)
	SHADER_PARAMETER(uint32, FieldGlobalGridResolution)
	SHADER_PARAMETER(uint32, FieldGlobalGridBricksPerCellLog2)
END_SHADER_PARAMETER_STRUCT()

DECLARE_SCENE_UB_STRUCT(FMaterialCacheFieldParameters, MaterialCacheField, RENDERER_API)

static void GetMaterialCacheFieldParameters(
	const FMaterialCacheFieldBindingData& Binding,
	const FMaterialCacheGlobalFieldGridBindingData& GridBinding,
	FMaterialCacheFieldParameters& OutParameters)
{
	OutParameters.FieldAtlas        = Binding.AtlasTexture ? Binding.AtlasTexture : static_cast<FRHITexture*>(GBlackVolumeTexture->TextureRHI);
	OutParameters.FieldEntries      = Binding.EntryBufferSRV ? Binding.EntryBufferSRV : static_cast<FRHIShaderResourceView*>(GEmptyStructuredBufferWithUAV->ShaderResourceViewRHI);
	OutParameters.FieldBrickTable   = Binding.BrickTableSRV ? Binding.BrickTableSRV : static_cast<FRHIShaderResourceView*>(GEmptyStructuredBufferWithUAV->ShaderResourceViewRHI);
	OutParameters.FieldBrickBlocks  = Binding.BrickBlocksSRV ? Binding.BrickBlocksSRV : static_cast<FRHIShaderResourceView*>(GEmptyStructuredBufferWithUAV->ShaderResourceViewRHI);
	OutParameters.FieldBrickMoments = Binding.BrickMomentsSRV ? Binding.BrickMomentsSRV : static_cast<FRHIShaderResourceView*>(GEmptyStructuredBufferWithUAV->ShaderResourceViewRHI);
	OutParameters.FieldInvAtlasSize = Binding.InvAtlasSize;

	FRHIShaderResourceView* EmptyStructured = static_cast<FRHIShaderResourceView*>(GEmptyStructuredBufferWithUAV->ShaderResourceViewRHI);
	OutParameters.FieldGlobalGrid                 = GridBinding.GridSRV ? GridBinding.GridSRV : static_cast<FRHIShaderResourceView*>(GEmptyVertexBufferWithUAV->ShaderResourceViewRHI);
	OutParameters.FieldGlobalGridNodes            = GridBinding.NodesSRV ? GridBinding.NodesSRV : EmptyStructured;
	OutParameters.FieldGlobalGridContests         = GridBinding.ContestsSRV ? GridBinding.ContestsSRV : EmptyStructured;
	OutParameters.FieldGlobalGridBricks           = GridBinding.BricksSRV ? GridBinding.BricksSRV : EmptyStructured;
	OutParameters.FieldGlobalGridOriginHigh       = GridBinding.OriginHigh;
	OutParameters.FieldGlobalGridOriginLow        = GridBinding.OriginLow;
	OutParameters.FieldGlobalGridInvCellSize      = GridBinding.InvCellSize;
	OutParameters.FieldGlobalGridResolution       = GridBinding.Resolution;
	OutParameters.FieldGlobalGridBricksPerCellLog2 = GridBinding.BricksPerCellLog2;
}

static void GetDefaultMaterialCacheFieldParameters(FMaterialCacheFieldParameters& OutParameters, FRDGBuilder& GraphBuilder)
{
	GetMaterialCacheFieldParameters(FMaterialCacheFieldBindingData(), FMaterialCacheGlobalFieldGridBindingData(), OutParameters);
}

IMPLEMENT_SCENE_UB_STRUCT(FMaterialCacheFieldParameters, MaterialCacheField, GetDefaultMaterialCacheFieldParameters);

static TSharedPtr<const FMaterialCacheFieldData> GetPrimitiveMaterialCacheField(const FPrimitiveSceneProxy* Proxy)
{
	for (FMaterialCacheVirtualTextureRenderProxy* MaterialCacheProxy : Proxy->MaterialCacheRenderProxies)
	{
		if (MaterialCacheProxy && MaterialCacheProxy->FieldData.IsValid())
		{
			return MaterialCacheProxy->FieldData;
		}
	}

	return nullptr;
}

struct FMaterialCacheSceneExtensionData
{
	~FMaterialCacheSceneExtensionData()
	{
		checkf(SceneDataMap.IsEmpty(), TEXT("Released scene extension data with dangling references"));
	}

	FCriticalSection CriticalSection;

	/** Shared primitive data map */
	TMap<FPrimitiveComponentId, FMaterialCachePrimitiveData> SceneDataMap;

	/** Shared allocation data map */
	TMap<FMaterialCacheVirtualTextureAllocation*, FMaterialCacheAllocationSceneData> AllocationSceneDataMap;

	/** Every field currently in the scene */
	FMaterialCacheSceneFieldTree FieldTree;

	/** The same fields rasterized into world cells */
	FMaterialCacheGlobalFieldGrid GlobalFieldGrid;

	/** Tag offsets belonging to auto bound primitives */
	TMap<FPrimitiveComponentId, uint32> AutoBoundOwnTagOffsets;

	FMaterialCacheMemoryStat PrimitivesStat { GET_STATFNAME(STAT_MaterialCacheCpu_ScenePrimitives), EMaterialCacheMemoryKind::Cpu };
	FMaterialCacheMemoryStat FieldTreeStat { GET_STATFNAME(STAT_MaterialCacheCpu_SceneFieldTree), EMaterialCacheMemoryKind::Cpu };
};

static void UpdateMaterialCacheSceneMemoryStats(FMaterialCacheSceneExtensionData& Data)
{
#if STATS
	FScopeLock Lock(&Data.CriticalSection);

	SIZE_T PrimitiveBytes = Data.SceneDataMap.GetAllocatedSize() + Data.AllocationSceneDataMap.GetAllocatedSize() + Data.AutoBoundOwnTagOffsets.GetAllocatedSize();
	for (const TPair<FMaterialCacheVirtualTextureAllocation*, FMaterialCacheAllocationSceneData>& Pair : Data.AllocationSceneDataMap)
	{
		PrimitiveBytes += Pair.Value.Primitives.GetAllocatedSize();
	}

	Data.PrimitivesStat.Set(PrimitiveBytes);
	Data.FieldTreeStat.Set(Data.FieldTree.GetAllocatedSize());
#endif // STATS
}

class FMaterialCacheSceneExtensionUpdater : public ISceneExtensionUpdater
{
	DECLARE_SCENE_EXTENSION_UPDATER(FRenderer, FMaterialCacheSceneExtension);

public:
	FMaterialCacheSceneExtensionUpdater(FScene& InScene, FMaterialCacheSceneExtensionData& Data) : Scene(InScene), Data(Data)
	{
		
	}
	
	virtual void PreSceneUpdate(FRDGBuilder& GraphBuilder, const FScenePreUpdateChangeSet& ChangeSet) override
	{
		FMaterialCacheTagProvider& TagProvider = FMaterialCacheTagProvider::Get();
		FMaterialCacheFieldProvider& FieldProvider = FMaterialCacheFieldProvider::Get();

		// Process all remoted primitives
		for (FPrimitiveSceneInfo* PrimitiveSceneInfo : ChangeSet.RemovedPrimitiveSceneInfos)
		{
			FPrimitiveSceneProxy* Proxy = PrimitiveSceneInfo->Proxy;
			if (!Proxy || !Proxy->SupportsMaterialCache())
			{
				continue;
			}
			
			// Remove primitive associations
			for (FMaterialCacheVirtualTextureRenderProxy* MaterialCacheProxy : Proxy->MaterialCacheRenderProxies)
			{
				if (ensure(MaterialCacheProxy))
				{
					// Remove from tag provider
					TagProvider.Unregister(
						Scene.GetRenderScene(),
						PrimitiveSceneInfo->GetSceneData()->PrimitiveSceneId, 
						MaterialCacheProxy->Allocation
					);
					
					FMaterialCacheAllocationSceneData& SceneData = Data.AllocationSceneDataMap.FindOrAdd(MaterialCacheProxy->Allocation);
					SceneData.Primitives.Remove(PrimitiveSceneInfo->GetSceneData()->PrimitiveSceneId);
				}
			}

			uint32 AllocatedTag = Proxy->MaterialCacheDescriptor.TagOffset;
			
			// If this was auto-bound, remove it
			if (const uint32* AutoBoundOwnTagOffset = Data.AutoBoundOwnTagOffsets.Find(Proxy->GetPrimitiveComponentId()))
			{
				AllocatedTag = *AutoBoundOwnTagOffset;
				Data.AutoBoundOwnTagOffsets.Remove(Proxy->GetPrimitiveComponentId());
			}

			// TODO: Implies ownership, need to track references perhaps?
			FieldProvider.SetFieldEntry(AllocatedTag, nullptr);

			// If this has a field, we need to remove it
			if (const TSharedPtr<const FMaterialCacheFieldData> Field = GetPrimitiveMaterialCacheField(Proxy))
			{
				FieldProvider.Unregister(Field);
				Data.FieldTree.Unregister(Field);
				Data.GlobalFieldGrid.Unregister(Field);
			}

			// Free the tag
			TagProvider.FreePrimitiveTagOffset(AllocatedTag);
			Proxy->MaterialCacheDescriptor.TagOffset = UINT16_MAX;

			// Remove from tracked primitives
			Data.SceneDataMap.Remove(Proxy->GetPrimitiveComponentId());
		}
	}

	virtual void PostSceneUpdate(FRDGBuilder& GraphBuilder, const FScenePostUpdateChangeSet& ChangeSet) override
	{
		FMaterialCacheTagProvider& TagProvider = FMaterialCacheTagProvider::Get();
		FMaterialCacheFieldProvider& FieldProvider = FMaterialCacheFieldProvider::Get();
		TArray<FPrimitiveSceneInfo*> AutoBindPrimitives;

		// Process all added primitives
		for (FPrimitiveSceneInfo* PrimitiveSceneInfo : ChangeSet.AddedPrimitiveSceneInfos)
		{
			FPrimitiveSceneProxy* Proxy = PrimitiveSceneInfo->Proxy;
			if (!Proxy || !Proxy->SupportsMaterialCache())
			{
				continue;
			}

			// Allocate the primitive tag offset
			checkf(Proxy->MaterialCacheDescriptor.TagOffset == UINT16_MAX, TEXT("Primitive double-registration"));
			Proxy->MaterialCacheDescriptor.TagOffset = TagProvider.AllocatePrimitiveTagOffset();

			// Shouldn't be tracking this
			checkf(!Data.SceneDataMap.Contains(Proxy->GetPrimitiveComponentId()), TEXT("Dangling primitive scene data"));

			// Associate proxy to CID
			FMaterialCachePrimitiveData& PrimitiveData = Data.SceneDataMap.Add(Proxy->GetPrimitiveComponentId());
			PrimitiveData.Proxy = Proxy;

			// Resolved before the loop: the field's own slot needs the same tag entries written through it
			const TSharedPtr<const FMaterialCacheFieldData> PrimitiveField = GetPrimitiveMaterialCacheField(Proxy);
			const uint32 FieldTagOffset = PrimitiveField.IsValid() ? PrimitiveField->PrimitiveTagOffset : MATERIAL_CACHE_FIELD_INVALID_TAG;

			// A primitive carrying its own cache already resolves to its own field
			if (Proxy->AutoBindsMaterialCacheField() && !PrimitiveField.IsValid())
			{
				AutoBindPrimitives.Add(PrimitiveSceneInfo);
			}

			// Register all tag entries for the primitive
			for (FMaterialCacheVirtualTextureRenderProxy* MaterialCacheProxy : Proxy->MaterialCacheRenderProxies)
			{
				if (ensure(MaterialCacheProxy))
				{
					FMaterialCacheAllocationSceneData& SceneData = Data.AllocationSceneDataMap.FindOrAdd(MaterialCacheProxy->Allocation);
					SceneData.Primitives.Add(PrimitiveSceneInfo->GetSceneData()->PrimitiveSceneId);

					// TODO: We do need to flush on new primitive associations, but, could this be done better?
					MaterialCacheProxy->Flush(&Scene);

					// Register against tag provider
					TagProvider.Register(
						Scene.GetRenderScene(),
						PrimitiveSceneInfo->GetSceneData()->PrimitiveSceneId,
						MaterialCacheProxy->Allocation
					);
					
					UE::HLSL::FMaterialCacheTagEntry Entry;
					Entry.PackedUniform = PackMaterialCacheTextureDescriptor(MaterialCacheProxy->Allocation, MaterialCacheProxy->UVCoordinateIndex);

					const FGuid& TagGuid = MaterialCacheProxy->Allocation->Description.TagLayout.Guid;
					TagProvider.SetTagEntry(Proxy->MaterialCacheDescriptor.TagOffset, TagGuid, Entry);

					// If there's an owning field, set the entry to that field too (as the producer)
					if (FieldTagOffset != MATERIAL_CACHE_FIELD_INVALID_TAG)
					{
						TagProvider.SetTagEntry(FieldTagOffset, TagGuid, Entry);
					}
				}
			}

			// Register the field itself
			if (PrimitiveField)
			{
				FieldProvider.Register(PrimitiveField);
				Data.FieldTree.Register(PrimitiveField);
				Data.GlobalFieldGrid.Register(PrimitiveField);
			}

			// The header lives in the field's own reserved slot, which is what everything sharing the field resolves through
			if (FieldTagOffset != MATERIAL_CACHE_FIELD_INVALID_TAG)
			{
				FieldProvider.SetFieldEntry(FieldTagOffset, PrimitiveField);
			}

			// Also associate the owning primitives field itself
			FieldProvider.SetFieldEntry(Proxy->MaterialCacheDescriptor.TagOffset, PrimitiveField);
		}

		// Resolved in a second pass
		for (FPrimitiveSceneInfo* PrimitiveSceneInfo : AutoBindPrimitives)
		{
			FPrimitiveSceneProxy* Proxy = PrimitiveSceneInfo->Proxy;

			// Try to resolve which field matters
			const TSharedPtr<const FMaterialCacheFieldData> ResolvedField = Data.FieldTree.FindBestField(Proxy->GetBounds());
			if (!ResolvedField.IsValid() || ResolvedField->PrimitiveTagOffset == MATERIAL_CACHE_FIELD_INVALID_TAG)
			{
				continue;
			}

			// Add to tracked
			Data.AutoBoundOwnTagOffsets.Add(Proxy->GetPrimitiveComponentId(), Proxy->MaterialCacheDescriptor.TagOffset);

			Proxy->MaterialCacheDescriptor = PackMaterialCacheDescriptor(
				ResolvedField->PrimitiveTagOffset,
				Proxy->MaterialCacheDescriptor.UVChannel
			);
		}
	}

private:
	FScene& Scene;
	
	FMaterialCacheSceneExtensionData& Data;
};

FMaterialCacheSceneExtension::FMaterialCacheSceneExtension(FScene& InScene) : ISceneExtension(InScene)
{
	Data = MakeUnique<FMaterialCacheSceneExtensionData>();
}

bool FMaterialCacheSceneExtension::ShouldCreateExtension(FScene& Scene)
{
	return IsMaterialCacheEnabled(Scene.GetShaderPlatform());
}

FMaterialCacheGlobalFieldGrid& FMaterialCacheSceneExtension::GetGlobalFieldGrid() const
{
	return Data->GlobalFieldGrid;
}

ISceneExtensionUpdater* FMaterialCacheSceneExtension::CreateUpdater()
{
	return new FMaterialCacheSceneExtensionUpdater(Scene, *Data);
}

ISceneExtensionRenderer* FMaterialCacheSceneExtension::CreateRenderer(FSceneRendererBase& InSceneRenderer, const FEngineShowFlags& EngineShowFlags)
{
	return new FRenderer(InSceneRenderer, *this);
}

void FMaterialCacheSceneExtension::FRenderer::UpdateSceneUniformBuffer(FRDGBuilder& GraphBuilder, FSceneUniformBuffer& SceneUniformBuffer)
{
	FMaterialCacheGlobalFieldGrid& Grid = Extension.Data->GlobalFieldGrid;

	// Update origin for phase tracking
	if (!GetSceneRenderer().Views.IsEmpty())
	{
		Grid.SetViewOrigin(GetSceneRenderer().Views[0].ViewMatrices.GetViewOrigin());
	}

	// Update global grid
	Grid.SyncResidency();
	Grid.Update(GraphBuilder);
	UpdateMaterialCacheSceneMemoryStats(*Extension.Data);

	// Bind parameters
	FMaterialCacheFieldParameters Parameters;
	GetMaterialCacheFieldParameters(FMaterialCacheFieldProvider::Get().GetBindingData(), Grid.GetBindingData(), Parameters);
	SceneUniformBuffer.Set(SceneUB::MaterialCacheField, Parameters);
}

void FMaterialCacheSceneExtension::FRenderer::PreRender(FRDGBuilder& GraphBuilder)
{
	Extension.Data->GlobalFieldGrid.SyncBeforeConsumers(GraphBuilder);
}

FMaterialCachePrimitiveData* FMaterialCacheSceneExtension::GetPrimitiveData(FPrimitiveComponentId PrimitiveComponentId) const
{
	// Multi-consumer is fine
	check(IsInParallelRenderingThread());
	return Data->SceneDataMap.Find(PrimitiveComponentId);
}

FMaterialCacheAllocationSceneData* FMaterialCacheSceneExtension::GetAllocationSceneData(FMaterialCacheVirtualTextureAllocation* Allocation) const
{
	// Multi-consumer is fine
	check(IsInParallelRenderingThread());
	return Data->AllocationSceneDataMap.Find(Allocation);
}

void FMaterialCacheSceneExtension::UpdateTagUniforms(FPrimitiveComponentId PrimitiveComponentId)
{
	check(IsInRenderingThread());
	
	FMaterialCacheTagProvider& TagProvider = FMaterialCacheTagProvider::Get();
	
	if (FMaterialCachePrimitiveData* It = Data->SceneDataMap.Find(PrimitiveComponentId))
	{
		// The field reserves its own slot in the same tag tables, so it needs the same entries written through it
		const TSharedPtr<const FMaterialCacheFieldData> PrimitiveField = GetPrimitiveMaterialCacheField(It->Proxy);
		const uint32 FieldTagOffset = PrimitiveField.IsValid() ? PrimitiveField->PrimitiveTagOffset : MATERIAL_CACHE_FIELD_INVALID_TAG;

		// Update all tag entries for the primitive
		for (FMaterialCacheVirtualTextureRenderProxy* MaterialCacheProxy : It->Proxy->MaterialCacheRenderProxies)
		{
			if (ensure(MaterialCacheProxy))
			{
				UE::HLSL::FMaterialCacheTagEntry Entry;
				Entry.PackedUniform = PackMaterialCacheTextureDescriptor(MaterialCacheProxy->Allocation, MaterialCacheProxy->UVCoordinateIndex);

				const FGuid& TagGuid = MaterialCacheProxy->Allocation->Description.TagLayout.Guid;
				TagProvider.SetTagEntry(It->Proxy->MaterialCacheDescriptor.TagOffset, TagGuid, Entry);

				if (FieldTagOffset != MATERIAL_CACHE_FIELD_INVALID_TAG)
				{
					TagProvider.SetTagEntry(FieldTagOffset, TagGuid, Entry);
				}
			}
		}
	}
}

void FMaterialCacheSceneExtension::UpdateTagUniforms(FMaterialCacheVirtualTextureAllocation* Allocation)
{
	check(IsInRenderingThread());
	
	if (FMaterialCacheAllocationSceneData* It = Data->AllocationSceneDataMap.Find(Allocation))
	{
		for (FPrimitiveComponentId Primitive : It->Primitives)
		{
			UpdateTagUniforms(Primitive);
		}
	}
}

void FMaterialCacheSceneExtension::Register(FMaterialCacheVirtualTextureAllocation* Allocation)
{
	check(IsInRenderingThread());
	check(!Data->AllocationSceneDataMap.Contains(Allocation));
	Data->AllocationSceneDataMap.Add(Allocation);
	
	FMaterialCacheTagProvider& TagProvider = FMaterialCacheTagProvider::Get();
	TagProvider.Register(Allocation);
}

void FMaterialCacheSceneExtension::Unregister(FMaterialCacheVirtualTextureAllocation* Allocation)
{
	check(IsInRenderingThread());
	
	auto AllocationIt = Data->AllocationSceneDataMap.Find(Allocation);
	if (!AllocationIt)
	{
		check(false);
		return;
	}
	
	FMaterialCacheFieldProvider& FieldProvider = FMaterialCacheFieldProvider::Get();

	// Cleanup pending proxy references
	for (FPrimitiveComponentId Primitive : AllocationIt->Primitives)
	{
		if (auto PrimitiveIt = Data->SceneDataMap.Find(Primitive))
		{
			// The proxies own the only handle to the field snapshot, so the reference has to be released before they go
			const TSharedPtr<const FMaterialCacheFieldData> PrimitiveField = GetPrimitiveMaterialCacheField(PrimitiveIt->Proxy);

			for (FMaterialCacheVirtualTextureRenderProxy* MaterialCacheRenderProxy : PrimitiveIt->Proxy->MaterialCacheRenderProxies)
			{
				delete MaterialCacheRenderProxy;
			}

			PrimitiveIt->Proxy->MaterialCacheRenderProxies.Empty();

			// Is auto bound?
			const uint32* AutoBoundOwnTagOffset = Data->AutoBoundOwnTagOffsets.Find(Primitive);

			// TODO: Implies ownership, need to track references perhaps?
			FieldProvider.SetFieldEntry(
				AutoBoundOwnTagOffset ? *AutoBoundOwnTagOffset : PrimitiveIt->Proxy->MaterialCacheDescriptor.TagOffset,
				nullptr
			);

			if (PrimitiveField)
			{
				FieldProvider.Unregister(PrimitiveField);
				Data->FieldTree.Unregister(PrimitiveField);
				Data->GlobalFieldGrid.Unregister(PrimitiveField);
			}
		}
	}
	
	Data->AllocationSceneDataMap.Remove(Allocation);
	
	FMaterialCacheTagProvider& TagProvider = FMaterialCacheTagProvider::Get();
	TagProvider.Unregister(Allocation);
}

void FMaterialCacheSceneExtension::ClearCachedPrimitiveData()
{
	// Remove all cached commands for all tags
	for (auto&& [_, PrimitiveData] : Data->SceneDataMap)
	{
		PrimitiveData.CachedCommands.Tags.Empty();
	}
}
