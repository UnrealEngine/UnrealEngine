// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VT/IRuntimeVirtualTextureHost.h"

#include "EngineModule.h"
#include "RendererInterface.h"
#include "RenderingThread.h"
#include "VT/RuntimeVirtualTexture.h"

#if WITH_EDITOR
#include "VT/RuntimeVirtualTextureNotify.h"
#endif

/**
 * Container for render thread resources created for a URuntimeVirtualTexture object.
 * Any access to the resources should be on the render thread only so that access is serialized with the Init()/Release() render thread tasks.
 */
class FRuntimeVirtualTextureRenderResource
{
public:
	/** Getter for the virtual texture producer. */
	FVirtualTextureProducerHandle GetProducerHandle() const
	{
		return ProducerHandle;
	}

	/** Getter for the virtual texture allocation. */
	IAllocatedVirtualTexture* GetAllocatedVirtualTexture() const
	{
		checkSlow(IsInParallelRenderingThread());
		return AdaptiveVirtualTexture != nullptr ? AdaptiveVirtualTexture->GetAllocatedVirtualTexture() : AllocatedVirtualTexture;
	}

	/** Queues up render thread work to create resources and also releases any old resources. */
	void Init(IVirtualTexture* InProducer, FVTProducerDescription const& InProducerDesc, FAllocatedVTDescription const& InAllocatedVTDesc, FAdaptiveVTDescription const* InAdaptiveVTDesc)
	{
		FRuntimeVirtualTextureRenderResource* Resource = this;
		const bool bAdaptive = InAdaptiveVTDesc != nullptr;
		const FAdaptiveVTDescription AdaptiveVTDesc = bAdaptive ? *InAdaptiveVTDesc : FAdaptiveVTDescription();

		ENQUEUE_RENDER_COMMAND(FRuntimeVirtualTextureRenderResource_Init)(
			[Resource, InProducer, InProducerDesc, InAllocatedVTDesc, bAdaptive, AdaptiveVTDesc](FRHICommandList& RHICmdList)
		{
			FVirtualTextureProducerHandle OldProducerHandle = Resource->ProducerHandle;
			ReleaseVirtualTexture(Resource->AllocatedVirtualTexture);
			ReleaseVirtualTexture(Resource->AdaptiveVirtualTexture);
			Resource->ProducerHandle = GetRendererModule().RegisterVirtualTextureProducer(InProducerDesc, InProducer);

			FAllocatedVTDescription AllocatedVTDesc = InAllocatedVTDesc;
			for (uint32 LayerIndex = 0u; LayerIndex < InProducerDesc.NumTextureLayers; ++LayerIndex)
			{
				AllocatedVTDesc.ProducerHandle[LayerIndex] = Resource->ProducerHandle;
			}

			// Only one or none of these should be allocated...
			Resource->AllocatedVirtualTexture = !bAdaptive ? AllocateVirtualTexture(RHICmdList, AllocatedVTDesc) : nullptr;
			Resource->AdaptiveVirtualTexture = bAdaptive ? AllocateAdaptiveVirtualTexture(RHICmdList, AllocatedVTDesc, AdaptiveVTDesc) : nullptr;

			// Release old producer after new one is created so that any destroy callbacks can access the new producer
			GetRendererModule().ReleaseVirtualTextureProducer(OldProducerHandle);
		});
	}

	/** Queues up render thread work to release resources. */
	void Release()
	{
		FVirtualTextureProducerHandle ProducerHandleToRelease = ProducerHandle;
		ProducerHandle = FVirtualTextureProducerHandle();
		IAdaptiveVirtualTexture* AdaptiveVirtualTextureToRelease = AdaptiveVirtualTexture;
		AdaptiveVirtualTexture = nullptr;
		IAllocatedVirtualTexture* AllocatedVirtualTextureToRelease = AllocatedVirtualTexture;
		AllocatedVirtualTexture = nullptr;

		ENQUEUE_RENDER_COMMAND(FRuntimeVirtualTextureRenderResource_Release)(
			[ProducerHandleToRelease, AdaptiveVirtualTextureToRelease, AllocatedVirtualTextureToRelease](FRHICommandList& RHICmdList)
		{
			ReleaseVirtualTexture(AllocatedVirtualTextureToRelease);
			ReleaseVirtualTexture(AdaptiveVirtualTextureToRelease);
			GetRendererModule().ReleaseVirtualTextureProducer(ProducerHandleToRelease);
		});
	}

private:
	/** Allocate in the virtual texture system. */
	static IAllocatedVirtualTexture* AllocateVirtualTexture(FRHICommandListBase& RHICmdList, FAllocatedVTDescription const& InAllocatedVTDesc)
	{
		// Check for NumLayers avoids allocating for the null producer
		IAllocatedVirtualTexture* OutAllocatedVirtualTexture = nullptr;
		if (InAllocatedVTDesc.NumTextureLayers > 0)
		{
			OutAllocatedVirtualTexture = GetRendererModule().AllocateVirtualTexture(RHICmdList, InAllocatedVTDesc);
		}
		return OutAllocatedVirtualTexture;
	}

	/** Release our virtual texture allocation. */
	static void ReleaseVirtualTexture(IAllocatedVirtualTexture* InAllocatedVirtualTexture)
	{
		if (InAllocatedVirtualTexture != nullptr)
		{
			GetRendererModule().DestroyVirtualTexture(InAllocatedVirtualTexture);
		}
	}

	/** Allocate an adaptive virtual texture in the virtual texture system. */
	static IAdaptiveVirtualTexture* AllocateAdaptiveVirtualTexture(FRHICommandListBase& RHICmdList, FAllocatedVTDescription const& InAllocatedVTDesc, FAdaptiveVTDescription const& InAdaptiveVTDesc)
	{
		// Check for NumLayers avoids allocating for the null producer
		IAdaptiveVirtualTexture* OutAdaptiveVirtualTexture = nullptr;
		if (InAllocatedVTDesc.NumTextureLayers > 0)
		{
			OutAdaptiveVirtualTexture = GetRendererModule().AllocateAdaptiveVirtualTexture(RHICmdList, InAdaptiveVTDesc, InAllocatedVTDesc);
		}
		return OutAdaptiveVirtualTexture;
	}

	/** Release our adaptive virtual texture allocation. */
	static void ReleaseVirtualTexture(IAdaptiveVirtualTexture* InAdaptiveVirtualTexture)
	{
		if (InAdaptiveVirtualTexture != nullptr)
		{
			GetRendererModule().DestroyAdaptiveVirtualTexture(InAdaptiveVirtualTexture);
		}
	}

	FVirtualTextureProducerHandle ProducerHandle;
	IAllocatedVirtualTexture* AllocatedVirtualTexture = nullptr;
	IAdaptiveVirtualTexture* AdaptiveVirtualTexture = nullptr;
};

static struct FEngineRuntimeVirtualTextureHost final : IRuntimeVirtualTextureHost
{
	FEngineRuntimeVirtualTextureHost()
	{
		URuntimeVirtualTexture::SetHost(this);
	}

	virtual FRuntimeVirtualTextureRenderResource* CreateRenderResource() override
	{
		return new FRuntimeVirtualTextureRenderResource;
	}

	virtual void DestroyRenderResource(FRuntimeVirtualTextureRenderResource* Resource) override
	{
		Resource->Release();
		delete Resource;
	}

	virtual void InitRenderResource(FRuntimeVirtualTextureRenderResource& Resource, IVirtualTexture* Producer, const FVTProducerDescription& ProducerDesc, const FAllocatedVTDescription& AllocatedVTDesc, const FAdaptiveVTDescription* AdaptiveVTDesc) override
	{
		Resource.Init(Producer, ProducerDesc, AllocatedVTDesc, AdaptiveVTDesc);
	}

	virtual FVirtualTextureProducerHandle GetProducerHandle(const FRuntimeVirtualTextureRenderResource& Resource) override
	{
		return Resource.GetProducerHandle();
	}

	virtual IAllocatedVirtualTexture* GetAllocatedVirtualTexture(const FRuntimeVirtualTextureRenderResource& Resource) override
	{
		return Resource.GetAllocatedVirtualTexture();
	}

#if WITH_EDITOR
	virtual void NotifyRuntimeVirtualTextureChanged(const URuntimeVirtualTexture& Texture) override
	{
		RuntimeVirtualTexture::NotifyComponents(&Texture);
		RuntimeVirtualTexture::NotifyPrimitives(&Texture);
	}
#endif
} GEngineRuntimeVirtualTextureHost;
