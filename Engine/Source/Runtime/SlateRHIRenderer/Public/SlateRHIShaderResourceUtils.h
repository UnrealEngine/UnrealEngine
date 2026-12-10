// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

class FSlateShaderResource;
class UMaterialInterface;
class UTexture;

namespace UE::SlateRHI
{
	/**
	 * Returns the UTexture drawn by a resource of type ESlateShaderResource::TextureObject, or null for any other resource.
	 * Only reads the pointer the resource holds. The game thread rebinds it, so on the render thread the result can be stale,
	 * which is fine for a check (such as whether the texture is virtual) but not for a reference that must stay valid.
	 */
	SLATERHIRENDERER_API UTexture* GetShaderResourceTextureObject(const FSlateShaderResource* Resource);

	/** Returns the UI material drawn by a resource of type ESlateShaderResource::Material, or null for any other resource. */
	SLATERHIRENDERER_API UMaterialInterface* GetShaderResourceMaterialObject(const FSlateShaderResource* Resource);
}
