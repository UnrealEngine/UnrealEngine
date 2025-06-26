// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialCache/MaterialCacheVirtualTexture.h"
#include "Components/PrimitiveComponent.h"
#include "EngineModule.h"
#include "Interfaces/ITargetPlatform.h"
#include "RendererInterface.h"
#include "RendererModule.h"
#include "RenderUtils.h"
#include "ScenePrivate.h"
#include "ShaderPlatformCachedIniValue.h"
#include "TextureResource.h"
#include "VirtualTextureEnum.h"
#include "VirtualTexturing.h"
#include "MaterialCache/MaterialCache.h"
#include "MaterialCache/MaterialCacheABuffer.h"
#include "MaterialCache/MaterialCacheMeshProcessor.h"
#include "MaterialCache/MaterialCachePrimitiveData.h"
#include "MaterialCache/MaterialCacheSceneExtension.h"
#include "MaterialCache/MaterialCacheVirtualFinalizer.h"
#include "MaterialCache/MaterialCacheStackProvider.h"
#include "MaterialCache/MaterialCacheVirtualTextureDescriptor.h"
#include "MaterialCache/MaterialCacheVirtualTextureRenderProxy.h"
#include "Materials/MaterialRenderProxy.h"
#include "VT/VirtualTextureBuildSettings.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MaterialCacheVirtualTexture)

struct FMaterialCacheVirtualBaton
{
	FMaterialCacheSceneExtension* SceneExtension = nullptr;
	IAllocatedVirtualTexture*     VirtualTexture = nullptr;
	FPrimitiveComponentId         PrimitiveComponentId;
};

class FMaterialCacheVirtualProducer : public IVirtualTexture
{
public:
	FMaterialCacheVirtualProducer(FScene* Scene, FPrimitiveComponentId InPrimitiveComponentId, const FVTProducerDescription& InProducerDesc)
		: Finalizer(Scene, InPrimitiveComponentId, InProducerDesc)
		, Scene(Scene)
		, PrimitiveComponentId(InPrimitiveComponentId)
		, ProducerDesc(InProducerDesc)
	{
	
	}

public: /** IVirtualTexture */
	virtual ~FMaterialCacheVirtualProducer() override = default;

	virtual bool IsPageStreamed(uint8 vLevel, uint32 vAddress) const override
	{
		return false;
	}

	virtual FVTRequestPageResult RequestPageData(
		FRHICommandListBase& RHICmdList,
		const FVirtualTextureProducerHandle& ProducerHandle,
		uint8 LayerMask,
		uint8 vLevel,
		uint64 vAddress,
		EVTRequestPagePriority Priority
	) override
	{
		// Handle all requests in the owning scene's rendering cycle
		if (!Scene->GPUScene.IsRendering())
		{
			return FVTRequestPageResult(EVTRequestPageStatus::Saturated, 0u);
		}
		
#if WITH_EDITOR
		FMaterialCacheSceneExtension& Extension = Scene->GetExtension<FMaterialCacheSceneExtension>();

		// If any material is being cached, handle the request later
		// (Or if the proxy isn't ready, for any reason)
		FPrimitiveSceneProxy* Proxy = Extension.GetSceneProxy(PrimitiveComponentId);
		if (!Proxy || !IsMaterialCacheMaterialReady(Scene->GetShaderPlatform(), Proxy))
		{
			// Note: Used Saturated as Pending may still be processed the same update
			return FVTRequestPageResult(EVTRequestPageStatus::Saturated, 0u);
		}

		// Make sure we have primitive data attached
		FMaterialCachePrimitiveData* Data = Extension.GetPrimitiveData(PrimitiveComponentId);
		if (!Data)
		{
			return FVTRequestPageResult(EVTRequestPageStatus::Saturated, 0u);
		}
#endif // WITH_EDITOR
		
		// All pages are implicitly available
		return FVTRequestPageResult(EVTRequestPageStatus::Available, 0u);
	}

	virtual IVirtualTextureFinalizer* ProducePageData(
		FRHICommandListBase& RHICmdList,
		ERHIFeatureLevel::Type FeatureLevel,
		EVTProducePageFlags Flags,
		const FVirtualTextureProducerHandle& ProducerHandle,
		uint8 LayerMask,
		uint8 vLevel,
		uint64 vAddress,
		uint64 RequestHandle,
		const FVTProduceTargetLayer* TargetLayers
	) override
	{
		FMaterialCacheTileEntry Tile;
		Tile.Address = vAddress;
		Tile.Level = vLevel;

		for (int32 LayerIndex = 0; LayerIndex < ProducerDesc.NumTextureLayers; LayerIndex++)
		{
			Tile.TargetLayers.Add(TargetLayers[LayerIndex]);
		}
		
		Finalizer.AddTile(Tile);
		
		return &Finalizer;
	}

	/** Single finalizer per producer */
	FMaterialCacheVirtualFinalizer Finalizer;
	
private:
	/** Render scene, lifetime tied to the parent game virtual texture */
	FScene* Scene = nullptr;

	/** Owning component id, lifetime tied to the parent game virtual texture */
	FPrimitiveComponentId PrimitiveComponentId;

	FVTProducerDescription ProducerDesc;
};

class FMaterialCacheVirtualTextureResource : public FVirtualTexture2DResource
{
public:
	FMaterialCacheVirtualTextureResource(FSceneInterface* Scene, FPrimitiveComponentId InPrimitiveComponentId, FIntPoint InTileCount, int32 InTileSize, int32 InTileBorderSize)
		: Scene(Scene)
		, PrimitiveComponentId(InPrimitiveComponentId)
		, TileCount(InTileCount)
		, TileSize(InTileSize)
		, TileBorderSize(InTileBorderSize)
	{
		TextureName = TEXT("MaterialCacheVirtualTexture");
		
		MaxLevel = FMath::CeilLogTwo(FMath::Max(InTileCount.X, InTileCount.Y));
		
		GetMaterialCacheABufferPhysicalFormats({}, ABufferFormats);

		// Share the page table across all physical textures
		bSinglePhysicalSpace = true;
	}

	virtual uint32 GetNumLayers() const override
	{
		return ABufferFormats.Num();
	}
	
	virtual EPixelFormat GetFormat(uint32 LayerIndex) const override
	{
		return ABufferFormats[LayerIndex].Format;
	}
	
	virtual uint32 GetTileSize() const override
	{
		return TileSize;
	}
	
	virtual uint32 GetBorderSize() const override
	{
		return TileBorderSize;
	}
	
	virtual uint32 GetNumTilesX() const override
	{
		return TileCount.X;
	}
	
	virtual uint32 GetNumTilesY() const override
	{
		return TileCount.Y;
	}

	virtual uint32 GetNumMips() const override
	{
		return MaxLevel + 1;
	}

	virtual FIntPoint GetSizeInBlocks() const override
	{
		return 1;
	}

	virtual void InitRHI(FRHICommandListBase& RHICmdList) override
	{
		FSamplerStateInitializerRHI SamplerStateInitializer;
		SamplerStateInitializer.Filter = SF_Bilinear;
		SamplerStateRHI = GetOrCreateSamplerState(SamplerStateInitializer);

		// Create underlying producer
		FVTProducerDescription ProducerDesc;
		ProducerDesc.Name               = TextureName;
		ProducerDesc.FullNameHash       = GetTypeHash(TextureName);
		ProducerDesc.bContinuousUpdate  = false;
		ProducerDesc.Dimensions         = 2;
		ProducerDesc.TileSize           = TileSize;
		ProducerDesc.TileBorderSize     = TileBorderSize;
		ProducerDesc.BlockWidthInTiles  = TileCount.X;
		ProducerDesc.BlockHeightInTiles = TileCount.Y;
		ProducerDesc.DepthInTiles       = 1u;
		ProducerDesc.MaxLevel           = MaxLevel;
		ProducerDesc.NumTextureLayers   = ABufferFormats.Num();
		ProducerDesc.NumPhysicalGroups  = 1;
		ProducerDesc.Priority           = EVTProducerPriority::Normal;

		for (int32 LayerIndex = 0; LayerIndex < ABufferFormats.Num(); LayerIndex++)
		{
			ProducerDesc.LayerFormat[LayerIndex] = ABufferFormats[LayerIndex].Format;
			ProducerDesc.bIsLayerSRGB[LayerIndex] = ABufferFormats[LayerIndex].bIsSRGB;
			ProducerDesc.PhysicalGroupIndex[LayerIndex] = 0;
		}
		
		// Register producer on page feedback
		FMaterialCacheVirtualProducer* Producer = new FMaterialCacheVirtualProducer(Scene->GetRenderScene(), PrimitiveComponentId, ProducerDesc);
		ProducerHandle = GetRendererModule().RegisterVirtualTextureProducer(RHICmdList, ProducerDesc, Producer);
	}

private:
	/** Owning scene, lifetime tied to the parent game virtual texture */
	FSceneInterface* Scene = nullptr;
	
	/** Owning component id, lifetime tied to the parent game virtual texture */
	FPrimitiveComponentId PrimitiveComponentId;
	
	/** Physical formats */
	TArray<EMaterialCacheFormat, TInlineAllocator<MaterialCacheMaxABuffers>> ABufferFormats;

	/** Tiled properties */
	FIntPoint TileCount;
	uint32    TileSize       = 0;
	uint32    TileBorderSize = 0;
	uint32    MaxLevel       = 0;
	uint32    NumSourceMips  = 1;
};

UMaterialCacheVirtualTexture::UMaterialCacheVirtualTexture(const FObjectInitializer& ObjectInitializer) : Super(ObjectInitializer)
{
	VirtualTextureStreaming = false;

#if WITH_EDITORONLY_DATA
	CompressionNone = true;
	CompressionForceAlpha = true;
#endif // WITH_EDITORONLY_DATA
}

UMaterialCacheVirtualTexture::~UMaterialCacheVirtualTexture()
{
	
}

void UMaterialCacheVirtualTexture::CreateSceneProxy()
{
	// Get the resource on the game thread
	FVirtualTexture2DResource* VTResource = GetVirtualTexture2DResource();
	if (!VTResource)
	{
		return;
	}

	// May not exist if headless
	FScene* RenderScene = GetRenderScene();
	if (!RenderScene)
	{
		return;
	}

	FPrimitiveComponentId PrimitiveComponentId = OwningComponent->GetSceneData().PrimitiveSceneId;
	
	ENQUEUE_RENDER_COMMAND(AcquireVT)([this, VTResource, RenderScene, PrimitiveComponentId](FRHICommandListImmediate&)
	{
		FMaterialCacheSceneExtension& SceneExtension = RenderScene->SceneExtensions.GetExtension<FMaterialCacheSceneExtension>();
		
		// Must exist
		IAllocatedVirtualTexture* AllocatedVT = VTResource->GetAllocatedVT();
		if (!ensure(AllocatedVT))
		{
			return;
		}

		// Register this virtual texture to the scene
		FMaterialCacheProviderData ProviderData;
		ProviderData.Texture = AllocatedVT;
		SceneExtension.Register(PrimitiveComponentId, ProviderData);
	});
}

FMaterialCacheVirtualTextureRenderProxyInterface* UMaterialCacheVirtualTexture::CreateRenderProxy(uint32 UVCoordinateIndex)
{
	FVirtualTexture2DResource* VTResource = GetVirtualTexture2DResource();
	if (!VTResource)
	{
		return nullptr;
	}
	
	UMaterialCacheVirtualTextureRenderProxy* Proxy = new UMaterialCacheVirtualTextureRenderProxy();
	Proxy->PrimitiveCID      = OwningComponent->GetSceneData().PrimitiveSceneId;
	Proxy->UVCoordinateIndex = UVCoordinateIndex;

	// Stack providers are optional
	if (UMaterialCacheStackProvider* StackProvider = MaterialStackProvider.Get())
	{
		Proxy->StackProviderRenderProxy = TUniquePtr<FMaterialCacheStackProviderRenderProxy>(StackProvider->CreateRenderProxy());
	}

	// Render thread initialization
	ENQUEUE_RENDER_COMMAND(GetBackbufferFormatCmd)([Proxy, VTResource](FRHICommandListImmediate&)
	{
		Proxy->TextureDescriptor = PackMaterialCacheTextureDescriptor(VTResource, Proxy->UVCoordinateIndex);
	});

	return Proxy;
}

void UMaterialCacheVirtualTexture::Flush()
{
	// Get the resource on the game thread
	FVirtualTexture2DResource* VTResource = GetVirtualTexture2DResource();
	if (!VTResource)
	{
		return;
	}

	// Flush the full UV-range
	ENQUEUE_RENDER_COMMAND(MaterialCacheFlush)([VTResource](FRHICommandListBase&)
	{
		if (IAllocatedVirtualTexture* AllocatedVT = VTResource->GetAllocatedVT())
		{
			GetRendererModule().FlushVirtualTextureCache(AllocatedVT, FVector2f(0, 0), FVector2f(1, 1));
		}
	});
}

void UMaterialCacheVirtualTexture::Unregister()
{
	// May not exist if headless
	FScene* RenderScene = GetRenderScene();
	if (!RenderScene)
	{
		return;
	}

	FPrimitiveComponentId PrimitiveComponentId = OwningComponent->GetSceneData().PrimitiveSceneId;
	
	ENQUEUE_RENDER_COMMAND(ReleaseVT)([this, RenderScene, PrimitiveComponentId](FRHICommandListImmediate&)
	{
		FMaterialCacheSceneExtension& SceneExtension = RenderScene->SceneExtensions.GetExtension<FMaterialCacheSceneExtension>();

		// Unregister this virtual texture to the scene
		SceneExtension.Unregister(PrimitiveComponentId);

		// Remove pending Batons
		if (DestructionBaton)
		{
			GetRendererModule().RemoveAllVirtualTextureProducerDestroyedCallbacks(DestructionBaton);
			delete DestructionBaton;
		}
	});
}

void UMaterialCacheVirtualTexture::GetVirtualTextureBuildSettings(FVirtualTextureBuildSettings& OutSettings) const
{
	OutSettings.TileSize       = GetMaterialCacheTileWidth();
	OutSettings.TileBorderSize = GetMaterialCacheTileBorderWidth();
}

void UMaterialCacheVirtualTexture::UpdateResourceWithParams(EUpdateResourceFlags InFlags)
{	
	Super::UpdateResourceWithParams(InFlags);

	// Get the resource on the game thread
	FVirtualTexture2DResource* VTResource = GetVirtualTexture2DResource();
	if (!VTResource)
	{
		return;
	}

	// May not exist if headless
	FScene* RenderScene = GetRenderScene();
	if (!RenderScene)
	{
		return;
	}

	FPrimitiveComponentId PrimitiveComponentId = OwningComponent->GetSceneData().PrimitiveSceneId;
	ENQUEUE_RENDER_COMMAND(AcquireVT)([this, VTResource, RenderScene, PrimitiveComponentId](FRHICommandListImmediate&)
	{
		FMaterialCacheSceneExtension& SceneExtension = RenderScene->SceneExtensions.GetExtension<FMaterialCacheSceneExtension>();
		SceneExtension.Unregister(PrimitiveComponentId);
		
		// Acquire or allocate
		IAllocatedVirtualTexture* AllocatedVT = VTResource->AcquireAllocatedVT();
		if (!ensure(AllocatedVT))
		{
			return;
		}

		// Baton for destruction
		DestructionBaton = new FMaterialCacheVirtualBaton();
		DestructionBaton->SceneExtension       = &SceneExtension;
		DestructionBaton->VirtualTexture       = AllocatedVT;
		DestructionBaton->PrimitiveComponentId = PrimitiveComponentId;

		GetRendererModule().AddVirtualTextureProducerDestroyedCallback(
			AllocatedVT->GetProducerHandle(0),
			[](const FVirtualTextureProducerHandle&, void* InBaton)
			{
				const FMaterialCacheVirtualBaton* Baton = static_cast<const FMaterialCacheVirtualBaton*>(InBaton);
				Baton->SceneExtension->Unregister(Baton->PrimitiveComponentId, Baton->VirtualTexture);
				delete Baton;
			},
			DestructionBaton
		);
	});

	// Setup the needed proxies
	CreateSceneProxy();

	// Recreate the owning components scene proxy to update the relevant descriptor
	if (UPrimitiveComponent* PrimitiveComponent = OwningComponent.Get())
	{
		PrimitiveComponent->MarkRenderStateDirty();
	}
}

EMaterialValueType UMaterialCacheVirtualTexture::GetMaterialType() const
{
	return MCT_TextureVirtual;
}

float UMaterialCacheVirtualTexture::GetSurfaceWidth() const
{
	return GetMaterialCacheTileWidth() * TileCount.X;
}

float UMaterialCacheVirtualTexture::GetSurfaceHeight() const
{
	return GetMaterialCacheTileWidth() * TileCount.Y;
}

uint32 UMaterialCacheVirtualTexture::GetSurfaceArraySize() const
{
	return 1;
}

float UMaterialCacheVirtualTexture::GetSurfaceDepth() const
{
	return 1;
}

ETextureClass UMaterialCacheVirtualTexture::GetTextureClass() const
{
	return ETextureClass::TwoD;
}

FTextureResource* UMaterialCacheVirtualTexture::CreateResource()
{
	check(IsInGameThread());
	
	if (!OwningComponent.Get())
	{
		UE_LOG(LogRenderer, Error, TEXT("Object space virtual texture requires an owning component"));
		return nullptr;
	}
	
	FVirtualTextureBuildSettings DefaultSettings;
	DefaultSettings.Init();
	GetVirtualTextureBuildSettings(DefaultSettings);

	return new FMaterialCacheVirtualTextureResource(
		OwningComponent->GetScene(),
		OwningComponent->GetPrimitiveSceneId(),
		TileCount,
		DefaultSettings.TileSize,
		DefaultSettings.TileBorderSize
	);
}

bool UMaterialCacheVirtualTexture::IsCurrentlyVirtualTextured() const
{
	return true;
}

FVirtualTexture2DResource* UMaterialCacheVirtualTexture::GetVirtualTexture2DResource()
{
	FTextureResource* Resource = GetResource();
	if (!Resource)
	{
		return nullptr;
	}
	
	return Resource->GetVirtualTexture2DResource();
}

FScene* UMaterialCacheVirtualTexture::GetRenderScene()
{
	UPrimitiveComponent* Component = OwningComponent.Get();
	if (!Component)
	{
		return nullptr;
	}
	
	FSceneInterface* Scene = Component->GetScene();
	if (!Scene)
	{
		return nullptr;
	}

	return Scene->GetRenderScene();
}

void UMaterialCacheVirtualTextureRenderProxy::Flush(FSceneInterface* Scene)
{
	// May not exist if headless
	FScene* RenderScene = Scene->GetRenderScene();
	if (!RenderScene)
	{
		return;
	}

	FMaterialCacheSceneExtension& SceneExtension = RenderScene->SceneExtensions.GetExtension<FMaterialCacheSceneExtension>();

	// Ignore missing registrations, not fatal
	if (FMaterialCachePrimitiveData* Data = SceneExtension.GetPrimitiveData(PrimitiveCID))
	{
		if (IAllocatedVirtualTexture* AllocatedVT = Data->Provider.Texture)
		{
			GetRendererModule().FlushVirtualTextureCache(AllocatedVT, FVector2f(0, 0), FVector2f(1, 1));
		}
	}
}
