// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "CoreTypes.h"

class UMeshComponent;
class UStaticMeshComponent;
class UTexture;
struct FImageView;

#define UE_API MESHPAINTINGCORE_API

/** Stateless operations on the mesh paint textures owned by mesh components. They need no tool, mode or selection. */
namespace UE::MeshPaintingCore
{
	/**
	 * Gives the component its own empty mesh paint texture, at the resolution the component asks for.
	 * @return False, and nothing changes, if the component already has a texture or doesn't support texture color painting.
	 */
	UE_API bool CreateComponentMeshPaintTexture(UStaticMeshComponent* InStaticMeshComponent);

	/** Gives the component its own mesh paint texture holding InImage, replacing the one it has. */
	UE_API void CreateComponentMeshPaintTexture(UStaticMeshComponent& InOutComponent, FImageView const& InImage);

	/** Removes the component's own mesh paint texture if it has one, else its shared texture asset reference. */
	UE_API void RemoveComponentMeshPaintTexture(UStaticMeshComponent& InOutComponent);

	/** Size in bytes of the platform data of the component's mesh paint texture. 0 while it compiles. */
	UE_API uint32 GetMeshPaintTextureResourceSize(UMeshComponent const& InComponent);

	/** The number of loaded components whose mesh paint texture is InTexture. */
	UE_API int32 GetMeshPaintTextureAssetUsageCount(UTexture const& InTexture);

	/** Whether a static mesh component among InComponents has a mesh paint texture whose size differs from the resolution it asks for. */
	UE_API bool CanFixTextureColors(TConstArrayView<UMeshComponent*> InComponents);

	/** Resizes the mesh paint textures CanFixTextureColors finds to the resolution their components ask for. */
	UE_API void FixTextureColors(TConstArrayView<UMeshComponent*> InComponents);
}

#undef UE_API
