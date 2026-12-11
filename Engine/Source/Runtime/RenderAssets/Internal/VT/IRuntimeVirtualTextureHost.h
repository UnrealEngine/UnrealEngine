// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "VirtualTexturing.h"

class FRuntimeVirtualTextureRenderResource;
class IAllocatedVirtualTexture;
class IVirtualTexture;
class URuntimeVirtualTexture;

/** What URuntimeVirtualTexture needs from the layers above RenderAssets. Registered with URuntimeVirtualTexture::SetHost. */
class IRuntimeVirtualTextureHost
{
public:
	// The render resource registers its producer with the renderer, so it lives above RenderAssets.

	/** Creates an empty render resource, or null when the resources can't be made. */
	virtual FRuntimeVirtualTextureRenderResource* CreateRenderResource() = 0;
	/** Queues the release of the render thread resources of Resource and deletes it. */
	virtual void DestroyRenderResource(FRuntimeVirtualTextureRenderResource* Resource) = 0;
	/**
	 * Queues render thread work that registers Producer, allocates the virtual texture and releases the old ones.
	 * The producer handle is filled into AllocatedVTDesc. AdaptiveVTDesc is null for a non adaptive allocation.
	 */
	virtual void InitRenderResource(FRuntimeVirtualTextureRenderResource& Resource, IVirtualTexture* Producer, const FVTProducerDescription& ProducerDesc, const FAllocatedVTDescription& AllocatedVTDesc, const FAdaptiveVTDescription* AdaptiveVTDesc) = 0;
	/** The producer of Resource. */
	virtual FVirtualTextureProducerHandle GetProducerHandle(const FRuntimeVirtualTextureRenderResource& Resource) = 0;
	/** The virtual texture allocation of Resource. Call on the render thread only. */
	virtual IAllocatedVirtualTexture* GetAllocatedVirtualTexture(const FRuntimeVirtualTextureRenderResource& Resource) = 0;

#if WITH_EDITOR
	/** Updates the components and primitives that use Texture after an edit. */
	virtual void NotifyRuntimeVirtualTextureChanged(const URuntimeVirtualTexture& Texture) = 0;
#endif

protected:
	~IRuntimeVirtualTextureHost() = default;
};
