// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SlateRHIShaderResourceUtils.h"

#include "SlateMaterialResource.h"
#include "SlateUTextureResource.h"

namespace UE::SlateRHI
{
	UTexture* GetShaderResourceTextureObject(const FSlateShaderResource* Resource)
	{
		if (Resource && Resource->GetType() == ESlateShaderResource::TextureObject)
		{
			return static_cast<const FSlateBaseUTextureResource*>(Resource)->GetTextureObject();
		}

		return nullptr;
	}

	UMaterialInterface* GetShaderResourceMaterialObject(const FSlateShaderResource* Resource)
	{
		if (Resource && Resource->GetType() == ESlateShaderResource::Material)
		{
			// Slate only reads the material, but callers that keep it alive need a reference the garbage collector can hold
			return const_cast<UMaterialInterface*>(static_cast<const FSlateMaterialResource*>(Resource)->GetMaterialObject());
		}

		return nullptr;
	}
}
