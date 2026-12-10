// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialCache/MaterialCacheVirtualTexture.h"
#include "EngineModule.h"
#include "Interfaces/ITargetPlatform.h"
#include "RendererInterface.h"
#include "TextureResource.h"
#include "VirtualTextureEnum.h"
#include "VirtualTexturing.h"
#include "VirtualTexturingFwd.h"
#include "MaterialCache/IMaterialCacheTagProvider.h"
#include "MaterialCache/IMaterialCacheVirtualTextureAllocation.h"
#include "MaterialCache/IMaterialCacheVirtualTextureAllocator.h"
#include "MaterialCache/MaterialCache.h"
#include "MaterialCache/MaterialCacheAttribute.h"
#include "MaterialCache/MaterialCacheField.h"
#include "MaterialCache/MaterialCacheMeshProcessor.h"
#include "MaterialCache/MaterialCacheStackProvider.h"
#include "MaterialCache/MaterialCacheVirtualTextureRenderProxy.h"
#include "VT/VirtualTextureBuildSettings.h"
#include "VT/VirtualTextureBuilder.h"
#include "VT/VirtualTexture.h"
#include "VT/VirtualTextureLevelRedirector.h"
#include "VT/UploadingVirtualTexture.h"

#if WITH_EDITORONLY_DATA
#include "RenderCooker/TextureBuildData.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(MaterialCacheVirtualTexture)

class FMaterialCacheVirtualTextureResource : public FTextureResource
{
public:
	FMaterialCacheVirtualTextureResource(FSceneInterface* Scene, const FMaterialCacheTagLayout& TagLayout, FIntPoint InTileCount, int32 InMaxLevel, int32 InTileSize, int32 InTileBorderSize, bool bSharedShading, FVirtualTextureBuiltData* InStreamingVTData = nullptr, int32 InStreamLowMips = 0)
		: Scene(Scene)
		, TagLayout(TagLayout)
		, TileCount(InTileCount)
		, TileSize(InTileSize)
		, TileBorderSize(InTileBorderSize)
		, MaxLevel(InMaxLevel)
		, bSharedShading(bSharedShading)
		, StreamingVTData(InStreamingVTData)
		, StreamLowMips(InStreamLowMips)
	{
	}

	virtual void InitRHI(FRHICommandListBase& RHICmdList) override
	{
		static FName TextureName = TEXT("MaterialCacheVirtualTexture");
		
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
		ProducerDesc.NumTextureLayers   = TagLayout.Layers.Num();
		ProducerDesc.NumPhysicalGroups  = 1;
		ProducerDesc.Priority           = EVTProducerPriority::Normal;
		
		// Always put it in a single pool so we can sample it globally
		ProducerDesc.bRequiresSinglePhysicalPool = true;

		for (int32 LayerIndex = 0; LayerIndex < TagLayout.Layers.Num(); LayerIndex++)
		{
			ProducerDesc.LayerFormat[LayerIndex]        = TagLayout.Layers[LayerIndex].StorageFormat;
			ProducerDesc.bIsLayerSRGB[LayerIndex]       = TagLayout.Layers[LayerIndex].bIsSRGB;
			ProducerDesc.PhysicalGroupIndex[LayerIndex] = 0;
		}
		
		FMaterialCacheVirtualTextureDescription Desc;
		Desc.ProducerDesc = ProducerDesc;
		Desc.bSharedShading = bSharedShading;
		Desc.TagLayout = TagLayout;
		Desc.StreamingVTData = StreamingVTData;
		Desc.StreamLowMips = StreamLowMips;

		IMaterialCacheVirtualTextureAllocator* Allocator = GetRendererModule().GetMaterialCacheVirtualTextureAllocator();
		Allocation = Allocator->Allocate(RHICmdList, Scene, Desc);
	}

	virtual void ReleaseRHI() override
	{
		IMaterialCacheVirtualTextureAllocator* Allocator = GetRendererModule().GetMaterialCacheVirtualTextureAllocator();
		Allocator->Deallocate(Allocation);
	}
	
	FMaterialCacheVirtualTextureAllocation* GetAllocationChecked()
	{
		check(IsInRenderingThread());
		check(Allocation);
		return Allocation;
	}
	
	FMaterialCacheVirtualTextureAllocation* GetAllocation()
	{
		check(IsInRenderingThread());
		return Allocation;
	}

private:
	/** Owning scene, lifetime tied to the parent game virtual texture */
	FSceneInterface* Scene = nullptr;
	
	/** Physical formats */
	FMaterialCacheTagLayout TagLayout;
	
	/** Backing allocation */
	FMaterialCacheVirtualTextureAllocation* Allocation = nullptr;
	
	/** Tiled properties */
	FIntPoint TileCount;
	uint32    TileSize       = 0;
	uint32    TileBorderSize = 0;
	uint32    MaxLevel       = 0;
	uint32    NumSourceMips  = 1;
	bool      bSharedShading = false;
	
	/** Streaming data */
	FVirtualTextureBuiltData* StreamingVTData = nullptr;
	int32 StreamLowMips = 0;
};

UMaterialCacheVirtualTexture::UMaterialCacheVirtualTexture(const FObjectInitializer& ObjectInitializer) : Super(ObjectInitializer)
{
	VirtualTextureStreaming = false;

#if WITH_EDITORONLY_DATA
	GetPartial<FTextureBuildData>().CompressionNone = true;
	GetPartial<FTextureBuildData>().CompressionForceAlpha = true;
#endif // WITH_EDITORONLY_DATA
}

UMaterialCacheVirtualTexture::~UMaterialCacheVirtualTexture()
{
	
}

FMaterialCacheVirtualTextureRenderProxy* UMaterialCacheVirtualTexture::CreateRenderProxy(const FBox2f& UVRegion, uint32 UVCoordinateIndex)
{
	FMaterialCacheVirtualTextureResource* Resource = GetPrivateResource();
	if (!Resource)
	{
		return nullptr;
	}
	
	FMaterialCacheVirtualTextureRenderProxy* Proxy = new FMaterialCacheVirtualTextureRenderProxy();
	Proxy->UVRegion = UVRegion;
	Proxy->UVCoordinateIndex = UVCoordinateIndex;
	Proxy->WorldUnitsPerUV = WorldUnitsPerUV;

	if (Field)
	{
		Proxy->FieldData = Field->CreateRenderData();
	}

	// Stack providers are optional
	if (UMaterialCacheStackProvider* StackProvider = MaterialStackProvider.Get())
	{
		Proxy->StackProviderRenderProxy = TUniquePtr<FMaterialCacheStackProviderRenderProxy>(StackProvider->CreateRenderProxy());
	}

	// Render thread initialization
	ENQUEUE_RENDER_COMMAND(GetBackbufferFormatCmd)([Proxy, Resource](FRHICommandListImmediate&)
	{
		Proxy->Allocation = Resource->GetAllocation();
	});

	return Proxy;
}

float UMaterialCacheVirtualTexture::GetWorldTexelSize(int32 MipLevel) const
{
	const float TexelsPerUV = static_cast<float>(GetRuntimeTileCount().X * GetMaterialCacheTileWidth());

	return WorldUnitsPerUV / TexelsPerUV * static_cast<float>(1 << FMath::Max(MipLevel, 0));
}

int32 UMaterialCacheVirtualTexture::GetMipLevelForWorldTexelSize(float WorldTexelSize) const
{
	// Unknown scale, or finer than full resolution?
	const float FinestTexelSize = GetWorldTexelSize(0);
	if (FinestTexelSize <= 0.0f || WorldTexelSize <= FinestTexelSize)
	{
		return 0;
	}

	return FMath::Min(FMath::FloorToInt32(FMath::Log2(WorldTexelSize / FinestTexelSize)), GetRuntimeMaxLevel());
}

FMaterialCacheTagLayout UMaterialCacheVirtualTexture::GetRuntimeLayout() const
{
	FMaterialCacheTagLayout Layout;

	// Tags are optional
	if (UMaterialCacheVirtualTextureTag* TagHandle = Tag.Get())
	{
		Layout = TagHandle->GetRuntimeLayout();
	}

	// If there's no valid layers, or its invalid, assume defaults
	if (!Layout.Layers.Num())
	{
		PackMaterialCacheAttributeLayers(DefaultMaterialCacheAttributes, Layout.Layers);
	}

	return Layout;
}

void UMaterialCacheVirtualTexture::Flush()
{
	// Get the resource on the game thread
	FMaterialCacheVirtualTextureResource* Resource = GetPrivateResource();
	if (!Resource)
	{
		return;
	}

	// Flush the full UV-range
	ENQUEUE_RENDER_COMMAND(MaterialCacheFlush)([Resource](FRHICommandListBase&)
	{
		if (FMaterialCacheVirtualTextureAllocation* Allocation = Resource->GetAllocation())
		{
			if (Allocation->VirtualTexture)
			{
				GetRendererModule().FlushVirtualTextureCache(Allocation->VirtualTexture, FVector2f(0, 0), FVector2f(1, 1));
			}
		}
	});
}

void UMaterialCacheVirtualTexture::Unregister()
{		
	// May not exist if headless
	FSceneInterface* Scene = GetScene();
	if (!Scene)
	{
		return;
	}

	// Get the resource on the game thread
	FMaterialCacheVirtualTextureResource* Resource = GetPrivateResource();
	if (!Resource)
	{
		return;
	}
	
	ENQUEUE_RENDER_COMMAND(ReleaseVT)([this, Resource](FRHICommandListImmediate&)
	{
		FMaterialCacheVirtualTextureAllocation* Allocation = Resource->GetAllocation();
		if (!ensure(Allocation))
		{
			return;
		}
			
		IMaterialCacheTagProvider* TagProvider = GetRendererModule().GetMaterialCacheTagProvider();
		TagProvider->Unregister(Allocation);
	});
}

void UMaterialCacheVirtualTexture::RecreateAllocation()
{
	// Get the resource on the game thread
	FMaterialCacheVirtualTextureResource* Resource = GetPrivateResource();
	if (!Resource)
	{
		return;
	}
	
	ENQUEUE_RENDER_COMMAND(ReleaseVT)([this, Resource](FRHICommandListImmediate& RHICmdList)
	{
		FMaterialCacheVirtualTextureAllocation* Allocation = Resource->GetAllocation();
		if (!ensure(Allocation))
		{
			return;
		}

		IMaterialCacheVirtualTextureAllocator* Allocator = GetRendererModule().GetMaterialCacheVirtualTextureAllocator();
		Allocator->Reallocate(RHICmdList, Allocation);
	});
}

FIntPoint UMaterialCacheVirtualTexture::GetRuntimeTileCount() const
{
	FIntPoint TaggedTileCount;
	
	if (UMaterialCacheVirtualTextureTag* TagHandle = Tag.Get())
	{
		TaggedTileCount = TileCount * TagHandle->TileCountMultiplier;
	}
	else
	{
		TaggedTileCount = TileCount;
	}

	TaggedTileCount = TaggedTileCount.ComponentMax(FIntPoint(1, 1));

	return FIntPoint(
		static_cast<int32>(FMath::Min(FMath::RoundUpToPowerOfTwo(static_cast<uint32>(TaggedTileCount.X)), VIRTUALTEXTURE_MAX_PAGETABLE_SIZE)),
		static_cast<int32>(FMath::Min(FMath::RoundUpToPowerOfTwo(static_cast<uint32>(TaggedTileCount.Y)), VIRTUALTEXTURE_MAX_PAGETABLE_SIZE))
	);
}

int32 UMaterialCacheVirtualTexture::GetRuntimeMaxLevel() const
{
	// Count levels from the shorter side and cap to the page table because the allocated virtual texture cannot hold levels past either
	return FMath::Min<int32>(FMath::CeilLogTwo(static_cast<uint32>(GetRuntimeTileCount().GetMin())), VIRTUALTEXTURE_LOG2_MAX_PAGETABLE_SIZE - 1);
}

void UMaterialCacheVirtualTexture::GetVirtualTextureBuildSettings(FVirtualTextureBuildSettings& OutSettings) const
{
	OutSettings.TileSize       = GetMaterialCacheTileWidth();
	OutSettings.TileBorderSize = GetMaterialCacheTileBorderWidth();
}

EMaterialValueType UMaterialCacheVirtualTexture::GetMaterialType() const
{
	return MCT_TextureVirtual;
}

float UMaterialCacheVirtualTexture::GetSurfaceWidth() const
{
	return GetMaterialCacheTileWidth() * GetRuntimeTileCount().X;
}

float UMaterialCacheVirtualTexture::GetSurfaceHeight() const
{
	return GetMaterialCacheTileWidth() * GetRuntimeTileCount().Y;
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

	// Owning component may have released this texture
	if (!OwningComponent.Get())
	{
		return nullptr;
	}

	if (!OwningComponent->GetScene())
	{
		return nullptr;
	}
	
	FVirtualTextureBuildSettings DefaultSettings;
	DefaultSettings.Init();
	GetVirtualTextureBuildSettings(DefaultSettings);

	// Get streaming VT data if available
	FVirtualTextureBuiltData* BuiltVTData = nullptr;
	if (StreamingTexture && GetStreamLowMips() > 0)
	{
		if (UVirtualTexture2D* StreamingVT = StreamingTexture->GetVirtualTexture(EShadingPath::Deferred))
		{
			if (FTexturePlatformData* PlatformData = StreamingVT->GetPlatformData())
			{
				BuiltVTData = PlatformData->VTData;
			}
		}
	}

	return new FMaterialCacheVirtualTextureResource(
		OwningComponent->GetScene(),
		GetRuntimeLayout(),
		GetRuntimeTileCount(),
		GetRuntimeMaxLevel(),
		DefaultSettings.TileSize,
		DefaultSettings.TileBorderSize,
		bSharedShading,
		BuiltVTData,
		GetStreamLowMips()
	);
}

FMaterialCacheVirtualTextureResource* UMaterialCacheVirtualTexture::GetPrivateResource()
{
	FTextureResource* Resource = GetResource();
	if (!Resource)
	{
		return nullptr;
	}
	
	return static_cast<FMaterialCacheVirtualTextureResource*>(Resource);
}

FMaterialCacheVirtualTextureAllocation* UMaterialCacheVirtualTexture::GetAllocation(FTextureResource* Resource)
{
	return static_cast<FMaterialCacheVirtualTextureResource*>(Resource)->GetAllocation();
}

FMaterialCacheResidencyHandle UMaterialCacheVirtualTexture::RequestResidency(const FMaterialCacheResidencyParams& Params)
{
	check(IsInGameThread());

	TRefCountPtr<FMaterialCacheResidencyTask> Task = new FMaterialCacheResidencyTask(Params);

	// Must have resource
	FMaterialCacheVirtualTextureResource* Resource = GetPrivateResource();
	if (!Resource)
	{
		Task->SetStatus(EMaterialCacheResidencyStatus::RejectedNoAllocation);
		return FMaterialCacheResidencyHandle(Task.GetReference());
	}

	ENQUEUE_RENDER_COMMAND(RegisterMaterialCacheResidency)([Resource, Task](FRHICommandListImmediate&)
	{
		// Must have allocation
		FMaterialCacheVirtualTextureAllocation* Allocation = Resource->GetAllocation();
		if (!Allocation)
		{
			Task->SetStatus(EMaterialCacheResidencyStatus::RejectedNoAllocation);
			return;
		}

		IMaterialCacheVirtualTextureAllocator* Allocator = GetRendererModule().GetMaterialCacheVirtualTextureAllocator();
		Allocator->RegisterResidencyTask(Allocation, Task.GetReference());
	});

	return FMaterialCacheResidencyHandle(Task.GetReference());
}

#if WITH_EDITOR

void UMaterialCacheVirtualTexture::InitializeStreamingTexture(uint32 InSizeX, uint32 InSizeY, uint8* InData)
{
	if (!StreamingTexture)
	{
		UE_LOGF(LogVirtualTexturing, Error, "MaterialCache::InitializeStreamingTexture - No streaming texture");
		return;
	}

	// Get the resource on the game thread
	FMaterialCacheVirtualTextureResource* Resource = GetPrivateResource();
	if (!Resource)
	{
		UE_LOGF(LogVirtualTexturing, Warning, "MaterialCache::InitializeStreamingTexture - Invalid resource");
		return;
	}
	
	// Ignore empty tags
	FMaterialCacheTagLayout Layout = GetRuntimeLayout();
	if (Layout.Layers.IsEmpty())
	{
		UE_LOGF(LogVirtualTexturing, Warning, "MaterialCache::InitializeStreamingTexture - Empty tag");
		return;
	}
	
	const int32 StreamLowMips = GetStreamLowMips();

	// Setup build
	FVirtualTextureBuildDesc BuildDesc;
	BuildDesc.TileSize = GetMaterialCacheTileWidth();
	BuildDesc.TileBorderSize = GetMaterialCacheTileBorderWidth();
	BuildDesc.bSinglePhysicalSpace = true;
	BuildDesc.LayerCount = Layout.Layers.Num();
	BuildDesc.LayerFormats.AddDefaulted(BuildDesc.LayerCount);
	BuildDesc.LayerFormatSettings.AddDefaulted(BuildDesc.LayerCount);
	BuildDesc.InSizeX = InSizeX;
	BuildDesc.InSizeY = InSizeY;
	BuildDesc.InData = InData;
	
	// Hash for invalidation queries
	StreamingBuildHash = CalculateStreamingBuildHash();
	BuildDesc.BuildHash = StreamingBuildHash;

	// Per layer properties
	for (int32 LayerIndex = 0; LayerIndex < BuildDesc.LayerCount; LayerIndex++)
	{
		const FMaterialCacheLayer& Layer = Layout.Layers[LayerIndex];

		// Expected source format, compression handled by the builder
		const EPixelFormat StorageFormat = Layer.StorageFormat;
		BuildDesc.LayerFormats[LayerIndex] = IsMaterialCacheFormatSingleSource(StorageFormat) ? TSF_G16 : TSF_BGRA8;

		// Derive compression settings from the format
		FTextureFormatSettings& FormatSettings = BuildDesc.LayerFormatSettings[LayerIndex];
		FormatSettings.CompressionSettings = (StorageFormat == PF_BC5) ? TC_Normalmap
			: (StorageFormat == PF_BC7) ? TC_BC7
			: (StorageFormat == PF_BC4) ? TC_Alpha
			: IsMaterialCacheFormatSingleSource(StorageFormat) ? TC_Grayscale
			: TC_Default;
		FormatSettings.CompressionNone       = !IsBlockCompressedFormat(StorageFormat);
		FormatSettings.CompressionNoAlpha    = (StorageFormat == PF_DXT1 || StorageFormat == PF_BC5);
		FormatSettings.CompressionForceAlpha = (StorageFormat == PF_DXT5);
		FormatSettings.CompressionYCoCg      = Layer.bYCoCg;
		FormatSettings.SRGB                  = Layer.bIsSRGB;
	}

	// Avoid dangling streaming data in allocated VT
	ENQUEUE_RENDER_COMMAND(ClearStreamingData)([Resource](FRHICommandListImmediate& RHICmdList)
	{
		if (FMaterialCacheVirtualTextureAllocation* Allocation = Resource->GetAllocation())
		{
			IMaterialCacheVirtualTextureAllocator* Allocator = GetRendererModule().GetMaterialCacheVirtualTextureAllocator();
			Allocator->UpdateStreamingData(RHICmdList, Allocation, nullptr, 0);
		}
	});
	
	// Wait for clear
	FlushRenderingCommands();

	// Actually invoke the build, async
	StreamingTexture->BuildTexture(EShadingPath::Deferred, BuildDesc, false);
	StreamingTexture->Modify();

	// Get built data
	FVirtualTextureBuiltData* BuiltData = nullptr;
	if (UVirtualTexture2D* BuiltVT = StreamingTexture->GetVirtualTexture(EShadingPath::Deferred))
	{
		if (FTexturePlatformData* PlatformData = BuiltVT->GetPlatformData())
		{
			BuiltData = PlatformData->VTData;
		}
	}

	// Update streaming data on allocation
	ENQUEUE_RENDER_COMMAND(UpdateMaterialCacheStreamingData)([Resource, BuiltData, StreamLowMips](FRHICommandListImmediate& RHICmdList)
	{
		if (FMaterialCacheVirtualTextureAllocation* Allocation = Resource->GetAllocation())
		{
			IMaterialCacheVirtualTextureAllocator* Allocator = GetRendererModule().GetMaterialCacheVirtualTextureAllocator();
			Allocator->UpdateStreamingData(RHICmdList, Allocation, BuiltData, StreamLowMips);
		}
	});
}

uint64 UMaterialCacheVirtualTexture::CalculateStreamingBuildHash() const
{
	FMaterialCacheTagLayout Layout = GetRuntimeLayout();

	uint64 Hash = 0;
	Hash = HashCombine(Hash, GetTypeHash(GetRuntimeTileCount().X));
	Hash = HashCombine(Hash, GetTypeHash(GetRuntimeTileCount().Y));
	Hash = HashCombine(Hash, GetTypeHash(GetMaterialCacheTileWidth()));
	Hash = HashCombine(Hash, GetTypeHash(GetMaterialCacheTileBorderWidth()));
	Hash = HashCombine(Hash, GetTypeHash(GetStreamLowMips()));
	Hash = HashCombine(Hash, GetTypeHash(Layout.Layers.Num()));

	for (const FMaterialCacheLayer& Layer : Layout.Layers)
	{
		Hash = HashCombine(Hash, GetTypeHash(Layer.StorageFormat));
		Hash = HashCombine(Hash, GetTypeHash(Layer.RenderFormat));
		Hash = HashCombine(Hash, GetTypeHash(Layer.bIsSRGB));
		Hash = HashCombine(Hash, GetTypeHash(Layer.bYCoCg));
	}

	if (UMaterialCacheVirtualTextureTag* TagHandle = Tag.Get())
	{
		Hash = HashCombine(Hash, GetTypeHash(TagHandle->GetRuntimeLayout().Guid));
	}

	return Hash;
}

bool UMaterialCacheVirtualTexture::IsStreamingTextureInvalid() const
{
	if (GetStreamLowMips() <= 0 || !StreamingTexture)
	{
		return false;
	}

	UVirtualTexture2D* BuiltTexture = StreamingTexture->GetVirtualTexture(EShadingPath::Deferred);
	if (!BuiltTexture)
	{
		return true;
	}

	return StreamingBuildHash != CalculateStreamingBuildHash();
}

#endif // WITH_EDITOR

FSceneInterface* UMaterialCacheVirtualTexture::GetScene()
{
	USceneComponent* Component = OwningComponent.Get();
	if (!Component)
	{
		return nullptr;
	}
	
	return Component->GetScene();
}

void FMaterialCacheVirtualTextureRenderProxy::Flush(FSceneInterface* Scene)
{
	IMaterialCacheVirtualTextureAllocator* Allocator = GetRendererModule().GetMaterialCacheVirtualTextureAllocator();
	Allocator->Flush(Allocation, FVector2f::Zero(), FVector2f::One());
}

IVirtualTexture* CreateMaterialCacheStreamingProducer(
	IVirtualTexture* InProducer,
	FVirtualTextureBuiltData* InStreamingVTData,
	const FVTProducerDescription& InProducerDesc,
	int32 InStreamLowMips)
{
	// Just use the existing producer if not applicable
	if (!InStreamingVTData || InStreamLowMips <= 0)
	{
		return InProducer;
	}

	// Create underlying producer
	IVirtualTexture* StreamingProducer = new FUploadingVirtualTexture(
		FName(TEXT("MaterialCache::StreamingProducer")),
		InStreamingVTData,
		0
	);

	// Standard redirector for coarse -> SVT
	return new FVirtualTextureLevelRedirector(
		InProducer,
		StreamingProducer,
		FMath::Max(0, static_cast<int32>(InProducerDesc.MaxLevel) - InStreamLowMips)
	);
}
