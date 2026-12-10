// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Engine/TextureDefines.h"
#include "ImageCore.h"
#include "Math/Color.h"
#include "Math/Vector2D.h"

#define UE_API MESHPAINTINGCORE_API

class UStaticMeshComponent;

/**
 * Copies a component's mesh paint texture into its vertex colors, for platforms whose materials read vertex color where
 * others read the mesh paint texture.
 */
namespace UE::MeshPaintingCore
{
	/** Bilinear sample of an RGBA32F image at a UV, texel centres at (i + 0.5) / size, with the texture's addressing per axis. */
	UE_API FLinearColor SampleImageBilinear(FImageView const& InImage, FVector2f const& InUV, const TextureAddress InAddressX, const TextureAddress InAddressY);

	/**
	 * Rewrites the override vertex colors of every LOD from the component's mesh paint texture, sampled at each vertex's
	 * mesh paint UV. The colors hold the linear value the material reads. Modifies the component, so a surrounding
	 * transaction makes it undoable. False without a static mesh or a readable mesh paint texture.
	 */
	UE_API bool PropagateMeshPaintTextureToVertexColors(UStaticMeshComponent& InOutComponent);
}

#undef UE_API
