// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

class IVirtualTexture;
class UVirtualTexture2D;
struct FVTProducerDescription;

namespace RuntimeVirtualTexture
{
	/** Helper function to create a streaming virtual texture producer. */
	ENGINE_API IVirtualTexture* CreateStreamingTextureProducer(
		UVirtualTexture2D* InStreamingTexture,
		FVTProducerDescription const& InOwnerProducerDesc,
		FVTProducerDescription& OutStreamingProducerDesc);

	/** Helper function to bind a runtime virtual texture producer to a streaming producer. Returns the new combined producer. */
	ENGINE_API IVirtualTexture* BindStreamingTextureProducer(
		IVirtualTexture* InProducer,
		IVirtualTexture* InStreamingProducer,
		int32 InTransitionLevel);
}
